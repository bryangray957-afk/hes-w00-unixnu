#ifndef HES_PROBE_UEFI_MIN_H
#define HES_PROBE_UEFI_MIN_H

#include <stddef.h>
#include <stdint.h>

#define EFIAPI

typedef uint8_t  BOOLEAN;
typedef uint8_t  UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef uint64_t UINT64;
typedef uint64_t UINTN;
typedef int64_t  INTN;
typedef uint16_t CHAR16;
typedef void     VOID;
typedef VOID    *EFI_HANDLE;
typedef UINT64   EFI_STATUS;
typedef UINT64   EFI_PHYSICAL_ADDRESS;
typedef UINT64   EFI_VIRTUAL_ADDRESS;
typedef UINTN    EFI_TPL;

#define EFI_ERROR_BIT             (0x8000000000000000ULL)
#define EFI_ENCODE_ERROR(code)    (EFI_ERROR_BIT | (UINT64)(code))
#define EFI_SUCCESS               (0ULL)
#define EFI_BUFFER_TOO_SMALL      EFI_ENCODE_ERROR(5)
#define EFI_NOT_FOUND             EFI_ENCODE_ERROR(14)
#define EFI_ERROR(status)         (((status) & EFI_ERROR_BIT) != 0)

#define FALSE 0
#define TRUE  1

typedef struct {
    UINT32 Data1;
    UINT16 Data2;
    UINT16 Data3;
    UINT8  Data4[8];
} EFI_GUID;

typedef struct {
    UINT64 Signature;
    UINT32 Revision;
    UINT32 HeaderSize;
    UINT32 CRC32;
    UINT32 Reserved;
} EFI_TABLE_HEADER;

typedef enum {
    EfiReservedMemoryType,
    EfiLoaderCode,
    EfiLoaderData,
    EfiBootServicesCode,
    EfiBootServicesData,
    EfiRuntimeServicesCode,
    EfiRuntimeServicesData,
    EfiConventionalMemory,
    EfiUnusableMemory,
    EfiACPIReclaimMemory,
    EfiACPIMemoryNVS,
    EfiMemoryMappedIO,
    EfiMemoryMappedIOPortSpace,
    EfiPalCode,
    EfiPersistentMemory,
    EfiUnacceptedMemoryType,
    EfiMaxMemoryType
} EFI_MEMORY_TYPE;

typedef enum {
    AllHandles,
    ByRegisterNotify,
    ByProtocol
} EFI_LOCATE_SEARCH_TYPE;

typedef struct {
    UINT32               Type;
    UINT32               Pad;
    EFI_PHYSICAL_ADDRESS PhysicalStart;
    EFI_VIRTUAL_ADDRESS  VirtualStart;
    UINT64               NumberOfPages;
    UINT64               Attribute;
} EFI_MEMORY_DESCRIPTOR;

typedef struct {
    EFI_GUID VendorGuid;
    VOID    *VendorTable;
} EFI_CONFIGURATION_TABLE;

typedef struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL;

typedef EFI_STATUS (EFIAPI *EFI_TEXT_STRING)(
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This,
    CHAR16                          *String
);

struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL {
    VOID           *Reset;
    EFI_TEXT_STRING OutputString;
    VOID           *TestString;
    VOID           *QueryMode;
    VOID           *SetMode;
    VOID           *SetAttribute;
    VOID           *ClearScreen;
    VOID           *SetCursorPosition;
    VOID           *EnableCursor;
    VOID           *Mode;
};

typedef EFI_STATUS (EFIAPI *EFI_GET_MEMORY_MAP)(
    UINTN                 *MemoryMapSize,
    EFI_MEMORY_DESCRIPTOR *MemoryMap,
    UINTN                 *MapKey,
    UINTN                 *DescriptorSize,
    UINT32                *DescriptorVersion
);

typedef EFI_STATUS (EFIAPI *EFI_ALLOCATE_POOL)(
    EFI_MEMORY_TYPE PoolType,
    UINTN           Size,
    VOID          **Buffer
);

typedef EFI_STATUS (EFIAPI *EFI_FREE_POOL)(
    VOID *Buffer
);

typedef EFI_STATUS (EFIAPI *EFI_HANDLE_PROTOCOL)(
    EFI_HANDLE Handle,
    EFI_GUID  *Protocol,
    VOID     **Interface
);

typedef EFI_STATUS (EFIAPI *EFI_EXIT)(
    EFI_HANDLE ImageHandle,
    EFI_STATUS ExitStatus,
    UINTN      ExitDataSize,
    CHAR16    *ExitData
);

typedef EFI_STATUS (EFIAPI *EFI_EXIT_BOOT_SERVICES)(
    EFI_HANDLE ImageHandle,
    UINTN      MapKey
);

typedef EFI_STATUS (EFIAPI *EFI_STALL)(
    UINTN Microseconds
);

typedef EFI_STATUS (EFIAPI *EFI_LOCATE_HANDLE_BUFFER)(
    EFI_LOCATE_SEARCH_TYPE SearchType,
    EFI_GUID              *Protocol,
    VOID                  *SearchKey,
    UINTN                 *NoHandles,
    EFI_HANDLE           **Buffer
);

typedef EFI_STATUS (EFIAPI *EFI_LOCATE_PROTOCOL)(
    EFI_GUID  *Protocol,
    VOID      *Registration,
    VOID     **Interface
);

typedef struct {
    EFI_TABLE_HEADER         Hdr;
    VOID                    *RaiseTPL;
    VOID                    *RestoreTPL;
    VOID                    *AllocatePages;
    VOID                    *FreePages;
    EFI_GET_MEMORY_MAP       GetMemoryMap;
    EFI_ALLOCATE_POOL        AllocatePool;
    EFI_FREE_POOL            FreePool;
    VOID                    *CreateEvent;
    VOID                    *SetTimer;
    VOID                    *WaitForEvent;
    VOID                    *SignalEvent;
    VOID                    *CloseEvent;
    VOID                    *CheckEvent;
    VOID                    *InstallProtocolInterface;
    VOID                    *ReinstallProtocolInterface;
    VOID                    *UninstallProtocolInterface;
    EFI_HANDLE_PROTOCOL      HandleProtocol;
    VOID                    *Reserved;
    VOID                    *RegisterProtocolNotify;
    VOID                    *LocateHandle;
    VOID                    *LocateDevicePath;
    VOID                    *InstallConfigurationTable;
    VOID                    *LoadImage;
    VOID                    *StartImage;
    EFI_EXIT                 Exit;
    VOID                    *UnloadImage;
    EFI_EXIT_BOOT_SERVICES   ExitBootServices;
    VOID                    *GetNextMonotonicCount;
    EFI_STALL                Stall;
    VOID                    *SetWatchdogTimer;
    VOID                    *ConnectController;
    VOID                    *DisconnectController;
    VOID                    *OpenProtocol;
    VOID                    *CloseProtocol;
    VOID                    *OpenProtocolInformation;
    VOID                    *ProtocolsPerHandle;
    EFI_LOCATE_HANDLE_BUFFER LocateHandleBuffer;
    EFI_LOCATE_PROTOCOL      LocateProtocol;
    VOID                    *InstallMultipleProtocolInterfaces;
    VOID                    *UninstallMultipleProtocolInterfaces;
    VOID                    *CalculateCrc32;
    VOID                    *CopyMem;
    VOID                    *SetMem;
    VOID                    *CreateEventEx;
} EFI_BOOT_SERVICES;

typedef struct {
    EFI_TABLE_HEADER                 Hdr;
    CHAR16                          *FirmwareVendor;
    UINT32                           FirmwareRevision;
    UINT32                           Pad;
    EFI_HANDLE                       ConsoleInHandle;
    VOID                            *ConIn;
    EFI_HANDLE                       ConsoleOutHandle;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *ConOut;
    EFI_HANDLE                       StandardErrorHandle;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *StdErr;
    VOID                            *RuntimeServices;
    EFI_BOOT_SERVICES               *BootServices;
    UINTN                            NumberOfTableEntries;
    EFI_CONFIGURATION_TABLE         *ConfigurationTable;
} EFI_SYSTEM_TABLE;

typedef struct {
    UINT32            Revision;
    UINT32            Pad0;
    EFI_HANDLE        ParentHandle;
    EFI_SYSTEM_TABLE *SystemTable;
    EFI_HANDLE        DeviceHandle;
    VOID             *FilePath;
    VOID             *Reserved;
    UINT32            LoadOptionsSize;
    UINT32            Pad1;
    VOID             *LoadOptions;
    VOID             *ImageBase;
    UINT64            ImageSize;
    EFI_MEMORY_TYPE   ImageCodeType;
    EFI_MEMORY_TYPE   ImageDataType;
    VOID             *Unload;
} EFI_LOADED_IMAGE_PROTOCOL;

typedef struct {
    UINT32 RedMask;
    UINT32 GreenMask;
    UINT32 BlueMask;
    UINT32 ReservedMask;
} EFI_PIXEL_BITMASK;

typedef enum {
    PixelRedGreenBlueReserved8BitPerColor,
    PixelBlueGreenRedReserved8BitPerColor,
    PixelBitMask,
    PixelBltOnly,
    PixelFormatMax
} EFI_GRAPHICS_PIXEL_FORMAT;

typedef struct {
    UINT32                    Version;
    UINT32                    HorizontalResolution;
    UINT32                    VerticalResolution;
    EFI_GRAPHICS_PIXEL_FORMAT PixelFormat;
    EFI_PIXEL_BITMASK         PixelInformation;
    UINT32                    PixelsPerScanLine;
} EFI_GRAPHICS_OUTPUT_MODE_INFORMATION;

typedef struct {
    UINT32                                MaxMode;
    UINT32                                Mode;
    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *Info;
    UINTN                                 SizeOfInfo;
    EFI_PHYSICAL_ADDRESS                  FrameBufferBase;
    UINTN                                 FrameBufferSize;
} EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE;

typedef struct {
    VOID                              *QueryMode;
    VOID                              *SetMode;
    VOID                              *Blt;
    EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE *Mode;
} EFI_GRAPHICS_OUTPUT_PROTOCOL;

/* Compile-time UEFI 2.10 AArch64 ABI layout assertions */
_Static_assert(offsetof(EFI_TABLE_HEADER, Reserved) == 0x14, "EFI_TABLE_HEADER layout");
_Static_assert(sizeof(EFI_TABLE_HEADER) == 0x18, "EFI_TABLE_HEADER size");

_Static_assert(offsetof(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL, OutputString) == 0x08, "ConOut.OutputString");

_Static_assert(offsetof(EFI_SYSTEM_TABLE, FirmwareVendor) == 0x18, "ST.FirmwareVendor");
_Static_assert(offsetof(EFI_SYSTEM_TABLE, FirmwareRevision) == 0x20, "ST.FirmwareRevision");
_Static_assert(offsetof(EFI_SYSTEM_TABLE, ConOut) == 0x40, "ST.ConOut");
_Static_assert(offsetof(EFI_SYSTEM_TABLE, BootServices) == 0x60, "ST.BootServices");
_Static_assert(offsetof(EFI_SYSTEM_TABLE, NumberOfTableEntries) == 0x68, "ST.NumberOfTableEntries");
_Static_assert(offsetof(EFI_SYSTEM_TABLE, ConfigurationTable) == 0x70, "ST.ConfigurationTable");

_Static_assert(offsetof(EFI_BOOT_SERVICES, GetMemoryMap) == 0x38, "BS.GetMemoryMap");
_Static_assert(offsetof(EFI_BOOT_SERVICES, AllocatePool) == 0x40, "BS.AllocatePool");
_Static_assert(offsetof(EFI_BOOT_SERVICES, FreePool) == 0x48, "BS.FreePool");
_Static_assert(offsetof(EFI_BOOT_SERVICES, HandleProtocol) == 0x98, "BS.HandleProtocol");
_Static_assert(offsetof(EFI_BOOT_SERVICES, Exit) == 0xD8, "BS.Exit");
_Static_assert(offsetof(EFI_BOOT_SERVICES, ExitBootServices) == 0xE8, "BS.ExitBootServices");
_Static_assert(offsetof(EFI_BOOT_SERVICES, Stall) == 0xF8, "BS.Stall");
_Static_assert(offsetof(EFI_BOOT_SERVICES, LocateHandleBuffer) == 0x138, "BS.LocateHandleBuffer");
_Static_assert(offsetof(EFI_BOOT_SERVICES, LocateProtocol) == 0x140, "BS.LocateProtocol");
_Static_assert(sizeof(EFI_BOOT_SERVICES) == 0x178, "EFI_BOOT_SERVICES size");

_Static_assert(offsetof(EFI_LOADED_IMAGE_PROTOCOL, ParentHandle) == 0x08, "LI.ParentHandle");
_Static_assert(offsetof(EFI_LOADED_IMAGE_PROTOCOL, DeviceHandle) == 0x18, "LI.DeviceHandle");
_Static_assert(offsetof(EFI_LOADED_IMAGE_PROTOCOL, LoadOptionsSize) == 0x30, "LI.LoadOptionsSize");
_Static_assert(offsetof(EFI_LOADED_IMAGE_PROTOCOL, LoadOptions) == 0x38, "LI.LoadOptions");
_Static_assert(offsetof(EFI_LOADED_IMAGE_PROTOCOL, ImageBase) == 0x40, "LI.ImageBase");
_Static_assert(offsetof(EFI_LOADED_IMAGE_PROTOCOL, ImageSize) == 0x48, "LI.ImageSize");

_Static_assert(offsetof(EFI_GRAPHICS_OUTPUT_PROTOCOL, Mode) == 0x18, "GOP.Mode");
_Static_assert(offsetof(EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE, FrameBufferBase) == 0x18, "GOPMode.FrameBufferBase");
_Static_assert(offsetof(EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE, FrameBufferSize) == 0x20, "GOPMode.FrameBufferSize");

_Static_assert(offsetof(EFI_MEMORY_DESCRIPTOR, PhysicalStart) == 0x08, "MemDesc.PhysicalStart");
_Static_assert(offsetof(EFI_MEMORY_DESCRIPTOR, NumberOfPages) == 0x18, "MemDesc.NumberOfPages");
_Static_assert(offsetof(EFI_MEMORY_DESCRIPTOR, Attribute) == 0x20, "MemDesc.Attribute");

/* Standard Protocol & Configuration Table GUIDs */
static const EFI_GUID gEfiLoadedImageProtocolGuid = {
    0x5B1B31A1U, 0x9562U, 0x11D2U, { 0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B }
};

static const EFI_GUID gEfiGraphicsOutputProtocolGuid = {
    0x9042A9DEU, 0x23DCU, 0x4A38U, { 0x96, 0xFB, 0x7A, 0xD0, 0x80, 0xF1, 0x6A, 0x2D }
};

static const EFI_GUID gEfiDtbTableGuid = {
    0xB1B621D5U, 0xF19CU, 0x41A5U, { 0x83, 0x0B, 0xD9, 0x15, 0x2C, 0x69, 0xAA, 0xE0 }
};

static const EFI_GUID gEfiAcpi20TableGuid = {
    0x8868E871U, 0xE4F1U, 0x11D3U, { 0xBC, 0x22, 0x00, 0x80, 0xC7, 0x3C, 0x88, 0x81 }
};

static const EFI_GUID gSmbios3TableGuid = {
    0xF2FD1544U, 0x9794U, 0x4A2CU, { 0x99, 0x2E, 0xE5, 0xBB, 0xCF, 0xF1, 0xD0, 0xF7 }
};

static const EFI_GUID gEfiMemoryAttributesTableGuid = {
    0xDCFA911DU, 0x26EBU, 0x469FU, { 0xA2, 0x20, 0x38, 0xB7, 0xDC, 0x46, 0x12, 0x20 }
};

#endif /* HES_PROBE_UEFI_MIN_H */
