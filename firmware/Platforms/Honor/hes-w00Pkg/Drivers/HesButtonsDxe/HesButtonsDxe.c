/** @file
  HesButtonsDxe: pure open-source hardware button input driver for the
  Honor WIN Tablet (HES-W00, SM8850P).

  Hardware verified from live HES-W00 fdt.dtb:
    Volume Up   : TLMM GPIO 101, active low (0x0F100000 + 101 * 0x1000 + 0x04)
    Volume Down : PMK8850 PON RESIN  (SPMI PPID 0x013, RT_STS bit 6)
    Power       : PMK8850 PON KPDPWR (SPMI PPID 0x013, RT_STS bit 7)

  Single-key fallback (if SPMI is unavailable):
    short press  (< 1.2 s) -> SCAN_DOWN
    long press  (>= 1.2 s) -> CHAR_CARRIAGE_RETURN

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/DevicePath.h>
#include <Protocol/SimpleTextIn.h>
#include <Protocol/SimpleTextInEx.h>

#define HES_TLMM_BASE          0x0F100000ULL
#define HES_TLMM_STRIDE        0x1000ULL
#define HES_VOLUP_GPIO         101U
#define HES_VOLUP_CFG          (HES_TLMM_BASE + (UINT64)HES_VOLUP_GPIO * HES_TLMM_STRIDE)
#define HES_VOLUP_IO           (HES_VOLUP_CFG + 0x04ULL)

#define HES_SPMI_CORE          0x0C400000ULL
#define HES_SPMI_MAP           0x0C403000ULL
#define HES_SPMI_OWNER         0x0C42A000ULL
#define HES_SPMI_OBSERVER      0x0C4C0000ULL
#define HES_SPMI_MAX_APIDS     8192U
#define HES_SPMI_PON_PPID      0x013U
#define HES_SPMI_PON_RT        0x10U
#define HES_SPMI_PON_PWR       0x80U
#define HES_SPMI_PON_RESIN     0x40U
#define HES_SPMI_NO_APID       0xFFFFU

#ifndef HES_BUTTONS_SPMI_PROBE
#define HES_BUTTONS_SPMI_PROBE 1
#endif

#define HES_TICK_100NS         200000ULL
#define HES_DEBOUNCE_SAMPLES   3U
#define HES_LONG_PRESS_TICKS   60U
#define HES_SPMI_DIVIDER       4U

#define HES_KEY_QUEUE_SIZE     32U
#define HES_MAX_KEY_NOTIFY     16U

#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH        Vendor;
  EFI_DEVICE_PATH_PROTOCOL  End;
} HES_KEYPAD_DEVICE_PATH;
#pragma pack()

STATIC HES_KEYPAD_DEVICE_PATH  mKeypadDevicePath = {
  {
    {
      HARDWARE_DEVICE_PATH,
      HW_VENDOR_DP,
      {
        (UINT8)sizeof (VENDOR_DEVICE_PATH),
        (UINT8)(sizeof (VENDOR_DEVICE_PATH) >> 8)
      }
    },
    { 0 }
  },
  {
    END_DEVICE_PATH_TYPE,
    END_ENTIRE_DEVICE_PATH_SUBTYPE,
    { (UINT8)sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 }
  }
};

typedef struct {
  EFI_KEY_DATA             KeyData;
  EFI_KEY_NOTIFY_FUNCTION  NotifyFunction;
  BOOLEAN                  InUse;
} HES_KEY_NOTIFY_ENTRY;

STATIC EFI_SIMPLE_TEXT_INPUT_PROTOCOL     mSimpleTextIn;
STATIC EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  mSimpleTextInEx;
STATIC EFI_EVENT                          mTimerEvent;
STATIC EFI_EVENT                          mWaitForKeyEvent;
STATIC EFI_EVENT                          mWaitForKeyExEvent;

STATIC EFI_KEY_DATA          mKeyQueue[HES_KEY_QUEUE_SIZE];
STATIC UINT32                mKeyHead;
STATIC UINT32                mKeyTail;
STATIC UINT32                mKeyCount;
STATIC HES_KEY_NOTIFY_ENTRY  mNotify[HES_MAX_KEY_NOTIFY];

STATIC UINT32   mTickCount;
STATIC BOOLEAN  mStablePressed;
STATIC UINT32   mDebounceCount;
STATIC UINT32   mPressTick;
STATIC BOOLEAN  mLongFired;
STATIC BOOLEAN  mSingleKeyMode = TRUE;

STATIC BOOLEAN  mSpmiReady;
STATIC UINT16   mPonApid = HES_SPMI_NO_APID;
STATIC BOOLEAN  mPrevResin;
STATIC BOOLEAN  mPrevPwr;

STATIC UINT32 HesMmioRead32 (IN UINT64 Address) {
  return *(volatile UINT32 *)(UINTN)Address;
}

STATIC VOID HesMmioWrite32 (IN UINT64 Address, IN UINT32 Value) {
  *(volatile UINT32 *)(UINTN)Address = Value;
  __asm__ volatile ("dsb sy" ::: "memory");
}

STATIC BOOLEAN HesSpmiRead (IN UINT16 Apid, IN UINT8 Reg, OUT UINT8 *Value) {
  UINT64  Observer = HES_SPMI_OBSERVER + (UINT64)Apid * 0x20ULL;
  UINT32  Status;
  UINTN   Index;

  if (Apid == HES_SPMI_NO_APID) {
    return FALSE;
  }

  HesMmioWrite32 (Observer, (1U << 27) | ((UINT32)Reg << 4));
  for (Index = 0; Index < 20000; Index++) {
    Status = HesMmioRead32 (Observer + 0x08);
    if ((Status & 1) != 0) {
      if ((Status & 0x0E) != 0) {
        return FALSE;
      }
      *Value = (UINT8)HesMmioRead32 (Observer + 0x18);
      return TRUE;
    }
  }
  return FALSE;
}

STATIC BOOLEAN HesSpmiInit (VOID) {
  UINT32  Version = HesMmioRead32 (HES_SPMI_CORE);
  UINT32  Count   = HesMmioRead32 (HES_SPMI_CORE + 4) & 0x1FFFU;
  UINT32  Index;
  UINT16  Found = HES_SPMI_NO_APID;
  UINT8   Rt;

  if ((Version < 0x70000000U) || (Count == 0) || (Count > HES_SPMI_MAX_APIDS)) {
    return FALSE;
  }

  for (Index = 0; Index < Count; Index++) {
    UINT32 Map = HesMmioRead32 (HES_SPMI_MAP + (UINT64)Index * 4);
    if ((Map == 0) || ((Map & 0x1FFFU) != HES_SPMI_PON_PPID)) {
      continue;
    }
    UINT32 Owner = HesMmioRead32 (HES_SPMI_OWNER + (UINT64)Index * 4) & 7U;
    if ((Found == HES_SPMI_NO_APID) || (Owner == 0)) {
      Found = (UINT16)Index;
    }
  }

  if (Found == HES_SPMI_NO_APID) {
    return FALSE;
  }
  if (!HesSpmiRead (Found, HES_SPMI_PON_RT, &Rt)) {
    return FALSE;
  }

  mPonApid = Found;
  return TRUE;
}

STATIC VOID HesVolUpGpioInit (VOID) {
  UINT32 Cfg = HesMmioRead32 (HES_VOLUP_CFG);
  if (((Cfg & 0x3CU) != 0) || ((Cfg & 0x200U) != 0)) {
    Cfg &= ~(0x3CU | 0x200U | (1U << 7));
    Cfg |= (1U << 6) | 0x3U;
    HesMmioWrite32 (HES_VOLUP_CFG, Cfg);
  }
}

STATIC VOID HesNotifyKey (IN EFI_KEY_DATA *KeyData) {
  for (UINT32 Index = 0; Index < HES_MAX_KEY_NOTIFY; Index++) {
    if (!mNotify[Index].InUse) {
      continue;
    }
    if ((mNotify[Index].KeyData.Key.ScanCode == KeyData->Key.ScanCode) &&
        (mNotify[Index].KeyData.Key.UnicodeChar == KeyData->Key.UnicodeChar)) {
      mNotify[Index].NotifyFunction (KeyData);
    }
  }
}

STATIC VOID HesEnqueueKey (IN UINT16 ScanCode, IN CHAR16 UnicodeChar) {
  EFI_KEY_DATA KeyData;

  if (mKeyCount >= HES_KEY_QUEUE_SIZE) {
    return;
  }

  ZeroMem (&KeyData, sizeof (KeyData));
  KeyData.Key.ScanCode            = ScanCode;
  KeyData.Key.UnicodeChar         = UnicodeChar;
  KeyData.KeyState.KeyShiftState  = EFI_SHIFT_STATE_VALID;
  KeyData.KeyState.KeyToggleState = 0;

  mKeyQueue[mKeyTail] = KeyData;
  mKeyTail            = (mKeyTail + 1) % HES_KEY_QUEUE_SIZE;
  mKeyCount++;

  HesNotifyKey (&KeyData);

  if (mWaitForKeyEvent != NULL) {
    gBS->SignalEvent (mWaitForKeyEvent);
  }
  if (mWaitForKeyExEvent != NULL) {
    gBS->SignalEvent (mWaitForKeyExEvent);
  }
}

STATIC VOID EFIAPI HesWaitForKey (IN EFI_EVENT Event, IN VOID *Context) {
  if (mKeyCount != 0) {
    gBS->SignalEvent (Event);
  }
}

STATIC VOID EFIAPI HesWaitForKeyEx (IN EFI_EVENT Event, IN VOID *Context) {
  if (mKeyCount != 0) {
    gBS->SignalEvent (Event);
  }
}

STATIC VOID EFIAPI HesButtonsTick (IN EFI_EVENT Event, IN VOID *Context) {
  mTickCount++;

  UINT32  Io  = HesMmioRead32 (HES_VOLUP_IO);
  BOOLEAN Raw = ((Io & 1U) == 0);

  if (Raw != mStablePressed) {
    mDebounceCount++;
    if (mDebounceCount >= HES_DEBOUNCE_SAMPLES) {
      mDebounceCount = 0;
      if (Raw) {
        mStablePressed = TRUE;
        mPressTick     = mTickCount;
        mLongFired     = FALSE;
        if (!mSingleKeyMode) {
          HesEnqueueKey (SCAN_UP, 0);
        }
      } else {
        mStablePressed = FALSE;
        if (mSingleKeyMode && !mLongFired) {
          HesEnqueueKey (SCAN_DOWN, 0);
        }
      }
    }
  } else {
    mDebounceCount = 0;
  }

  if (mSingleKeyMode && mStablePressed && !mLongFired) {
    if ((mTickCount - mPressTick) >= HES_LONG_PRESS_TICKS) {
      mLongFired = TRUE;
      HesEnqueueKey (0, CHAR_CARRIAGE_RETURN);
    }
  }

  if (mSpmiReady && ((mTickCount % HES_SPMI_DIVIDER) == 0)) {
    UINT8 Rt;
    if (HesSpmiRead (mPonApid, HES_SPMI_PON_RT, &Rt)) {
      BOOLEAN Pwr   = ((Rt & HES_SPMI_PON_PWR) != 0);
      BOOLEAN Resin = ((Rt & HES_SPMI_PON_RESIN) != 0);
      if (!mSingleKeyMode) {
        if (Pwr && !mPrevPwr) {
          HesEnqueueKey (0, CHAR_CARRIAGE_RETURN);
        }
        if (Resin && !mPrevResin) {
          HesEnqueueKey (SCAN_DOWN, 0);
        }
      }
      mPrevPwr   = Pwr;
      mPrevResin = Resin;
    }
  }
}

STATIC EFI_STATUS EFIAPI HesTextInReset (IN EFI_SIMPLE_TEXT_INPUT_PROTOCOL *This, IN BOOLEAN ExtendedVerification) {
  mKeyHead       = 0;
  mKeyTail       = 0;
  mKeyCount      = 0;
  mStablePressed = FALSE;
  mDebounceCount = 0;
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI HesTextInReadKeyStroke (IN EFI_SIMPLE_TEXT_INPUT_PROTOCOL *This, OUT EFI_INPUT_KEY *Key) {
  if (Key == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  if (mKeyCount == 0) {
    return EFI_NOT_READY;
  }
  Key->ScanCode    = mKeyQueue[mKeyHead].Key.ScanCode;
  Key->UnicodeChar = mKeyQueue[mKeyHead].Key.UnicodeChar;
  mKeyHead  = (mKeyHead + 1) % HES_KEY_QUEUE_SIZE;
  mKeyCount--;
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI HesTextInResetEx (IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL *This, IN BOOLEAN ExtendedVerification) {
  mKeyHead       = 0;
  mKeyTail       = 0;
  mKeyCount      = 0;
  mStablePressed = FALSE;
  mDebounceCount = 0;
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI HesTextInReadKeyStrokeEx (IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL *This, OUT EFI_KEY_DATA *KeyData) {
  if (KeyData == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  if (mKeyCount == 0) {
    return EFI_NOT_READY;
  }
  CopyMem (KeyData, &mKeyQueue[mKeyHead], sizeof (EFI_KEY_DATA));
  mKeyHead  = (mKeyHead + 1) % HES_KEY_QUEUE_SIZE;
  mKeyCount--;
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI HesTextInSetState (IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL *This, IN UINT8 *KeyToggleState) {
  if (KeyToggleState == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI HesTextInRegisterKeyNotify (
  IN  EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  IN  EFI_KEY_DATA                       *KeyData,
  IN  EFI_KEY_NOTIFY_FUNCTION             KeyNotificationFunction,
  OUT VOID                               **NotifyHandle
  )
{
  if ((KeyData == NULL) || (KeyNotificationFunction == NULL) || (NotifyHandle == NULL)) {
    return EFI_INVALID_PARAMETER;
  }
  for (UINT32 Index = 0; Index < HES_MAX_KEY_NOTIFY; Index++) {
    if (!mNotify[Index].InUse) {
      CopyMem (&mNotify[Index].KeyData, KeyData, sizeof (EFI_KEY_DATA));
      mNotify[Index].NotifyFunction = KeyNotificationFunction;
      mNotify[Index].InUse          = TRUE;
      *NotifyHandle                 = &mNotify[Index];
      return EFI_SUCCESS;
    }
  }
  return EFI_OUT_OF_RESOURCES;
}

STATIC EFI_STATUS EFIAPI HesTextInUnregisterKeyNotify (IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL *This, IN VOID *NotificationHandle) {
  for (UINT32 Index = 0; Index < HES_MAX_KEY_NOTIFY; Index++) {
    if (mNotify[Index].InUse && (&mNotify[Index] == NotificationHandle)) {
      ZeroMem (&mNotify[Index], sizeof (mNotify[Index]));
      return EFI_SUCCESS;
    }
  }
  return EFI_INVALID_PARAMETER;
}

EFI_STATUS EFIAPI HesButtonsDxeEntry (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable) {
  EFI_STATUS Status;
  EFI_HANDLE Handle = NULL;

  CopyMem (&mKeypadDevicePath.Vendor.Guid, &gQcomKeypadDeviceGuid, sizeof (EFI_GUID));

  ZeroMem (&mSimpleTextIn, sizeof (mSimpleTextIn));
  mSimpleTextIn.Reset         = HesTextInReset;
  mSimpleTextIn.ReadKeyStroke = HesTextInReadKeyStroke;

  ZeroMem (&mSimpleTextInEx, sizeof (mSimpleTextInEx));
  mSimpleTextInEx.Reset               = HesTextInResetEx;
  mSimpleTextInEx.ReadKeyStrokeEx     = HesTextInReadKeyStrokeEx;
  mSimpleTextInEx.SetState            = HesTextInSetState;
  mSimpleTextInEx.RegisterKeyNotify   = HesTextInRegisterKeyNotify;
  mSimpleTextInEx.UnregisterKeyNotify = HesTextInUnregisterKeyNotify;

  Status = gBS->CreateEvent (EVT_NOTIFY_WAIT, TPL_NOTIFY, HesWaitForKey, NULL, &mWaitForKeyEvent);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  mSimpleTextIn.WaitForKey = mWaitForKeyEvent;

  Status = gBS->CreateEvent (EVT_NOTIFY_WAIT, TPL_NOTIFY, HesWaitForKeyEx, NULL, &mWaitForKeyExEvent);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  mSimpleTextInEx.WaitForKeyEx = mWaitForKeyExEvent;

  HesVolUpGpioInit ();

#if HES_BUTTONS_SPMI_PROBE
  mSpmiReady = HesSpmiInit ();
#endif

  mSingleKeyMode = !mSpmiReady;

  Status = gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, HesButtonsTick, NULL, &mTimerEvent);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Status = gBS->SetTimer (mTimerEvent, TimerPeriodic, HES_TICK_100NS);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = gBS->InstallMultipleProtocolInterfaces (
                  &Handle,
                  &gEfiSimpleTextInProtocolGuid,
                  &mSimpleTextIn,
                  &gEfiSimpleTextInputExProtocolGuid,
                  &mSimpleTextInEx,
                  &gEfiDevicePathProtocolGuid,
                  &mKeypadDevicePath,
                  NULL
                  );
  return Status;
}
