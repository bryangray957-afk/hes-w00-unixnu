/*
 * HES-W00 Stage 1 Minimal Isolation Probe B: AllocatePool + gBS->Exit
 *
 * Zero ConOut, zero MRS, zero protocol lookups. Isolates AllocatePool +
 * gBS->Exit + KernelBL "EFI exit data:" UTF-16 round-trip.
 */

#include "uefi_min.h"

EFI_STATUS EFIAPI efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable) {
    static const char text[] = "PING_EXIT_OK";
    if (!SystemTable || !SystemTable->BootServices) {
        return EFI_NOT_FOUND;
    }
    EFI_BOOT_SERVICES *bs = SystemTable->BootServices;
    if (!bs->AllocatePool || !bs->Exit) {
        return EFI_NOT_FOUND;
    }

    CHAR16 *msg = NULL;
    EFI_STATUS st = bs->AllocatePool(EfiBootServicesData, 32U, (VOID **)&msg);
    if (EFI_ERROR(st) || !msg) {
        return EFI_ERROR(st) ? st : EFI_NOT_FOUND;
    }

    UINTN i = 0;
    for (; text[i] != '\0'; ++i) {
        msg[i] = (CHAR16)((UINT8)text[i]);
    }
    msg[i] = 0;

    bs->Exit(ImageHandle, EFI_SUCCESS, (UINTN)((i + 1U) * sizeof(CHAR16)), msg);
    return EFI_SUCCESS;
}
