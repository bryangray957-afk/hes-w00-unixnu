/**
  Honor WIN Tablet (HES-W00) SEC entry (adapted from baldurPkg/Sec).
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Library/PcdLib.h>
#include <Library/DebugLib.h>
#include <Library/PrePiLib.h>
#include <Library/DebugAgentLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/SerialPortLib.h>
#include <Library/PlatformSecLib.h>
#include <Library/PrePiHobListPointerLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/MemoryMapHelperLib.h>
#include <Library/TimerLib.h>
#include <Library/HobLib.h>

#include "Sec.h"

// Entry argument HOB GUID consumed by UniXNURamDiskDxe and DarwinBoot.
STATIC CONST EFI_GUID  mEntryArgHobGuid = {
  0xDAEE82E6, 0x8090, 0x4E72, { 0xBF, 0xB9, 0x78, 0xC1, 0x3C, 0xD4, 0xE3, 0x59 }
};

// Embedded Phase-2 payload HOB GUID consumed by HesPayloadDxe.
STATIC CONST EFI_GUID  mHesPayloadHobGuid = {
  0x8C4E2A19, 0x5F31, 0x4B62, { 0xA7, 0x1D, 0x90, 0xE3, 0x44, 0x6B, 0x2F, 0x58 }
};

typedef struct {
  UINT64  Base;
  UINT64  Size;
  UINT64  EntryFdt;
} HES_PAYLOAD_INFO;

#ifndef MDEPKG_NDEBUG
STATIC
VOID
ClearFrameBuffer (VOID)
{
  EFI_MEMORY_REGION_DESCRIPTOR FrameBufferRegion;

  ZeroMem (&FrameBufferRegion, sizeof (FrameBufferRegion));

  LocateMemoryRegionByName ("Display Reserved", &FrameBufferRegion);
  LocateMemoryRegionByName ("Display_Reserved", &FrameBufferRegion);

  if (FrameBufferRegion.Address != 0 && FrameBufferRegion.Length != 0) {
    ZeroMem ((VOID *)FrameBufferRegion.Address, FrameBufferRegion.Length);
    WriteBackInvalidateDataCacheRange ((VOID *)FrameBufferRegion.Address, FrameBufferRegion.Length);
  }
}

STATIC
VOID
PrintFirmwareVersion (VOID)
{
  ClearFrameBuffer ();

  DEBUG ((EFI_D_WARN, "\n"));
  DEBUG ((EFI_D_WARN, "Project Silicium for %a %a\n",            FixedPcdGetPtr (PcdSmbiosSystemManufacturer), FixedPcdGetPtr (PcdSmbiosSystemModel)));
  DEBUG ((EFI_D_WARN, "Firmware Version %s Build at %a on %a\n", PcdGetPtr (PcdFirmwareVersionString), __TIME__, __DATE__));
  DEBUG ((EFI_D_WARN, "\n"));
}
#endif

STATIC
EFI_STATUS
InitializeMemory (VOID)
{
  EFI_STATUS                    Status;
  EFI_MEMORY_REGION_DESCRIPTOR  UefiMemoryRegion;
  EFI_HOB_HANDOFF_INFO_TABLE   *HobList;

  LocateMemoryRegionByName ("DXE Heap", &UefiMemoryRegion);
  LocateMemoryRegionByName ("DXE_Heap", &UefiMemoryRegion);

  UINTN UefiMemoryBase = UefiMemoryRegion.Address;
  UINTN UefiMemorySize = UefiMemoryRegion.Length;

  if (UefiMemoryBase == 0 && UefiMemorySize == 0) {
    DEBUG ((EFI_D_ERROR, "Failed to Locate \"DXE Heap\" Memory Region!\n"));
    return EFI_NOT_FOUND;
  }

  HobList = HobConstructor ((VOID *)UefiMemoryBase, UefiMemorySize, (VOID *)UefiMemoryBase, (VOID *)(UefiMemoryBase + UefiMemorySize));
  PrePeiSetHobList (HobList);

  Status = MemoryPeim (UefiMemoryBase, UefiMemorySize);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  BuildStackHob (FixedPcdGet64 (PcdCPUCoresStackBase), FixedPcdGet32 (PcdCPUCorePrimaryStackSize));

  return EFI_SUCCESS;
}

STATIC
VOID
SecMain (
  IN UINT64  EntryFdt,
  IN UINT64  PayloadBase,
  IN UINT64  PayloadSize
  )
{
  EFI_STATUS Status;

  PlatformInitialize ();

#ifndef MDEPKG_NDEBUG
  Status = SerialPortInitialize ();
  if (EFI_ERROR (Status)) {
    return;
  }

  PrintFirmwareVersion ();

  InitializeDebugAgent (DEBUG_AGENT_INIT_POSTMEM_SEC, NULL, NULL);
  SaveAndSetDebugTimerInterrupt (TRUE);
#endif

  Status = InitializeMemory ();
  if (EFI_ERROR (Status)) {
    return;
  }

  if (EntryFdt != 0) {
    BuildGuidDataHob (&mEntryArgHobGuid, &EntryFdt, sizeof (EntryFdt));
  }

  // Publish the embedded Phase-2 payload (x2/x3) for HesPayloadDxe.
  if (PayloadSize != 0) {
    HES_PAYLOAD_INFO  PayloadInfo;

    PayloadInfo.Base     = PayloadBase;
    PayloadInfo.Size     = PayloadSize;
    PayloadInfo.EntryFdt = EntryFdt;
    BuildGuidDataHob (&mHesPayloadHobGuid, &PayloadInfo, sizeof (PayloadInfo));
  }

  BuildCpuHob (ArmGetPhysicalAddressBits (), PcdGet8 (PcdPrePiCpuIoSize));
  SetBootMode (BOOT_WITH_DEFAULT_SETTINGS);

  Status = PlatformPeim ();
  if (EFI_ERROR (Status)) {
    return;
  }

  ProcessLibraryConstructorList ();

  Status = DecompressFirstFv ();
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "Failed to Decompress FV! Status = %r\n", Status));
    return;
  }

  Status = LoadDxeCoreFromFv (NULL, 0);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "Failed to Load DXE Core! Status = %r\n", Status));
  }
}

VOID
SecEntry (
  IN UINT64  EntryFdt,
  IN UINT64  PayloadBase,
  IN UINT64  PayloadSize
  )
{
  ArmDisableDataCache ();
  ArmInvalidateInstructionCache ();
  ArmEnableInstructionCache ();

  InvalidateDataCacheRange ((VOID *)FixedPcdGet64 (PcdCPUCoresStackBase), FixedPcdGet32 (PcdCPUCorePrimaryStackSize));
  InvalidateDataCacheRange ((VOID *)FixedPcdGet64 (PcdFdBaseAddress),     FixedPcdGet32 (PcdFdSize));
  if (PayloadBase != 0 && PayloadSize != 0) {
    InvalidateDataCacheRange ((VOID *)(UINTN)PayloadBase, (UINTN)PayloadSize);
  }

  ASSERT (((UINTN)SecVectorTable & ARM_VECTOR_TABLE_ALIGNMENT) == 0);
  ArmWriteVBar ((UINTN)SecVectorTable);

  SecMain (EntryFdt, PayloadBase, PayloadSize);
}
