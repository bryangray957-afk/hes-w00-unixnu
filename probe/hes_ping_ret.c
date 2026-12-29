/*
 * HES-W00 Stage 1 Minimal Isolation Probe A: Immediate Return
 *
 * Zero UEFI BootServices/RuntimeServices calls, zero MRS, zero AllocatePool,
 * zero Exit, zero ConOut. Isolates LoadImage + StartImage + clean return.
 */

#include "uefi_min.h"

EFI_STATUS EFIAPI efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable) {
    (void)ImageHandle;
    (void)SystemTable;
    return EFI_SUCCESS;
}
