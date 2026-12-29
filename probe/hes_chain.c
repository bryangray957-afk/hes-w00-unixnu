/*
 * HES-W00 Stage 1.5 RAM-only KernelBL UEFI Chainloader (hes-chain.efi)
 *
 * Embeds clean-room Phase-1 SILICIUM_UEFI-RELEASE.fd (0x300000 bytes, zero
 * storage DXEs) and safely hands off execution to 0xC6900000 after:
 *   1. Validating FD size == 0x300000
 *   2. Validating neither FD blob nor handoff stub overlaps 0xC6800000..0xC6E50000
 *   3. Calling ExitBootServices() cleanly (aborts safely with ExitData on failure)
 *   4. Register-only cache flush + MMU/D-cache off + jump to 0xC6900000
 *
 * SPDX-License-Identifier: BSD-2-Clause-Patent
 */

#include "uefi_min.h"

#define HES_FD_DST_BASE       (0x00000000C6900000ULL)
#define HES_FD_EXPECTED_SIZE  (0x0000000000300000ULL)
#define HES_GUARD_BASE        (0x00000000C6800000ULL)
#define HES_GUARD_END         (0x00000000C6E50000ULL)

extern const UINT8 g_hes_fd_start[];
extern const UINT8 g_hes_fd_end[];
extern VOID hes_chain_handoff(const VOID *src, UINT64 dst, UINT64 len);

void *memset(void *dst, int value, size_t count) {
    UINT8 *p = (UINT8 *)dst;
    UINT8 v = (UINT8)value;
    for (size_t i = 0; i < count; ++i) {
        p[i] = v;
    }
    return dst;
}

void *memcpy(void *dst, const void *src, size_t count) {
    UINT8 *d = (UINT8 *)dst;
    const UINT8 *s = (const UINT8 *)src;
    for (size_t i = 0; i < count; ++i) {
        d[i] = s[i];
    }
    return dst;
}

static int ranges_overlap(UINT64 a_start, UINT64 a_end, UINT64 b_start, UINT64 b_end) {
    return (a_start < b_end) && (b_start < a_end);
}

static EFI_STATUS exit_with_ascii(EFI_HANDLE img, EFI_BOOT_SERVICES *bs, const char *msg, UINT64 err_hex) {
    static const char hex[] = "0123456789abcdef";
    UINTN len = 0;
    while (msg[len] != '\0' && len < 64U) {
        len++;
    }
    UINTN total = len + (err_hex != 0 ? 18U : 0U);
    if (!bs || !bs->AllocatePool || !bs->Exit) {
        return EFI_NOT_FOUND;
    }
    CHAR16 *buf = NULL;
    UINTN bytes = (total + 1U) * sizeof(CHAR16);
    EFI_STATUS st = bs->AllocatePool(EfiBootServicesData, bytes, (VOID **)&buf);
    if (EFI_ERROR(st) || !buf) {
        return EFI_NOT_FOUND;
    }
    UINTN p = 0;
    for (UINTN i = 0; i < len; ++i) {
        buf[p++] = (CHAR16)((UINT8)msg[i]);
    }
    if (err_hex != 0) {
        buf[p++] = (CHAR16)'0';
        buf[p++] = (CHAR16)'x';
        for (int shift = 60; shift >= 0; shift -= 4) {
            buf[p++] = (CHAR16)hex[(err_hex >> shift) & 0xFU];
        }
    }
    buf[p] = 0;
    bs->Exit(img, EFI_SUCCESS, (p + 1U) * sizeof(CHAR16), buf);
    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable) {
    if (!SystemTable || !SystemTable->BootServices) {
        return EFI_NOT_FOUND;
    }
    EFI_BOOT_SERVICES *bs = SystemTable->BootServices;

    UINT64 fd_start = (UINT64)(UINTN)g_hes_fd_start;
    UINT64 fd_end   = (UINT64)(UINTN)g_hes_fd_end;
    UINT64 fd_size  = (fd_end >= fd_start) ? (fd_end - fd_start) : 0ULL;

    if (fd_size != HES_FD_EXPECTED_SIZE) {
        return exit_with_ascii(ImageHandle, bs, "CHAIN_BAD_SIZE:", fd_size);
    }

    UINT64 stub_addr = (UINT64)(UINTN)&hes_chain_handoff;
    UINT64 stub_page = stub_addr & ~0xFFFULL;
    if (ranges_overlap(fd_start, fd_end, HES_GUARD_BASE, HES_GUARD_END) ||
        ranges_overlap(stub_page, stub_page + 0x1000ULL, HES_GUARD_BASE, HES_GUARD_END)) {
        return exit_with_ascii(ImageHandle, bs, "CHAIN_OVERLAP", 0);
    }

    if (!bs->GetMemoryMap || !bs->AllocatePool || !bs->FreePool || !bs->ExitBootServices) {
        return exit_with_ascii(ImageHandle, bs, "CHAIN_NO_BS_FN", 0);
    }

    EFI_STATUS last_st = EFI_NOT_FOUND;
    UINTN map_size = 0;
    UINTN map_key = 0;
    UINTN desc_size = 0;
    UINT32 desc_ver = 0;
    UINT8 *map_buf = NULL;

    for (int attempt = 0; attempt < 4; ++attempt) {
        map_size = 0;
        last_st = bs->GetMemoryMap(&map_size, NULL, &map_key, &desc_size, &desc_ver);
        if (last_st != EFI_BUFFER_TOO_SMALL || desc_size == 0) {
            return exit_with_ascii(ImageHandle, bs, "CHAIN_MMAP_PROBE_ERR:", last_st);
        }
        UINTN alloc_size = map_size + desc_size * 8U;
        if (map_buf) {
            bs->FreePool(map_buf);
            map_buf = NULL;
        }
        last_st = bs->AllocatePool(EfiBootServicesData, alloc_size, (VOID **)&map_buf);
        if (EFI_ERROR(last_st) || !map_buf) {
            return exit_with_ascii(ImageHandle, bs, "CHAIN_ALLOC_ERR:", last_st);
        }
        map_size = alloc_size;
        last_st = bs->GetMemoryMap(&map_size, (EFI_MEMORY_DESCRIPTOR *)map_buf, &map_key, &desc_size, &desc_ver);
        if (EFI_ERROR(last_st)) {
            continue;
        }
        last_st = bs->ExitBootServices(ImageHandle, map_key);
        if (!EFI_ERROR(last_st)) {
            hes_chain_handoff((const VOID *)(UINTN)fd_start, HES_FD_DST_BASE, fd_size);
        }
    }

    if (map_buf) {
        bs->FreePool(map_buf);
    }
    return exit_with_ascii(ImageHandle, bs, "CHAIN_EBS_ERR:", last_st);
}
