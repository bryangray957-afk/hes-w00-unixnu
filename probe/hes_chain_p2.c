/*
 * HES-W00 Phase 2 RAM-only KernelBL UEFI Chainloader (hes-chain-p2.efi)
 *
 * Embeds clean-room Phase-2 SILICIUM_UEFI-phase2-RELEASE.fd (0x300000 bytes)
 * AND a FAT32 / UNXNFAT1 payload image, relocates both safely in RAM after
 * ExitBootServices(), disables MMU/D-cache, and jumps to 0xC6900000 with:
 *   x0 = 0, x1 = 0, x2 = payload_dst, x3 = payload_size
 *
 * Zero ConOut calls; zero PE base relocations; zero FP/NEON; bti c entry.
 * SPDX-License-Identifier: BSD-2-Clause-Patent
 */

#include "uefi_min.h"

#define HES_FD_DST_BASE         (0x00000000C6900000ULL)
#define HES_FD_EXPECTED_SIZE    (0x0000000000300000ULL)
#define HES_GUARD_BASE          (0x00000000C6800000ULL)
#define HES_GUARD_END           (0x00000000C6E50000ULL)

/* Kernel reservation in MemoryMapLib.c: 0xC7800000..0xD7800000 (256 MiB). */
#define HES_PAYLOAD_DST_A       (0x00000000C7800000ULL)
#define HES_PAYLOAD_DST_B       (0x00000000CF800000ULL)
#define HES_PAYLOAD_MAX_SIZE    (0x0000000007F00000ULL)

extern const UINT8 g_hes_fd_start[];
extern const UINT8 g_hes_fd_end[];
extern const UINT8 g_hes_payload_start[];
extern const UINT8 g_hes_payload_end[];

extern VOID hes_chain_p2_handoff(
    const VOID *fd_src,
    UINT64 fd_dst,
    UINT64 fd_len,
    const VOID *payload_src,
    UINT64 payload_dst,
    UINT64 payload_len
);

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

    UINT64 fd_start      = (UINT64)(UINTN)g_hes_fd_start;
    UINT64 fd_end        = (UINT64)(UINTN)g_hes_fd_end;
    UINT64 fd_size       = (fd_end >= fd_start) ? (fd_end - fd_start) : 0ULL;

    UINT64 payload_start = (UINT64)(UINTN)g_hes_payload_start;
    UINT64 payload_end   = (UINT64)(UINTN)g_hes_payload_end;
    UINT64 payload_size  = (payload_end >= payload_start) ? (payload_end - payload_start) : 0ULL;

    if (fd_size != HES_FD_EXPECTED_SIZE) {
        return exit_with_ascii(ImageHandle, bs, "CHAIN2_BAD_FD_SIZE:", fd_size);
    }
    if (payload_size == 0ULL || (payload_size % 512ULL) != 0ULL || payload_size > HES_PAYLOAD_MAX_SIZE) {
        return exit_with_ascii(ImageHandle, bs, "CHAIN2_BAD_PL_SIZE:", payload_size);
    }

    UINT64 stub_addr = (UINT64)(UINTN)&hes_chain_p2_handoff;
    UINT64 stub_page = stub_addr & ~0xFFFULL;
    UINT64 stub_end  = stub_page + 0x1000ULL;

    if (ranges_overlap(fd_start, fd_end, HES_GUARD_BASE, HES_GUARD_END) ||
        ranges_overlap(payload_start, payload_end, HES_GUARD_BASE, HES_GUARD_END) ||
        ranges_overlap(stub_page, stub_end, HES_GUARD_BASE, HES_GUARD_END)) {
        return exit_with_ascii(ImageHandle, bs, "CHAIN2_GUARD_OVERLAP", 0);
    }

    /* Compute bounding span covering our loaded stub + FD + payload. */
    UINT64 img_min = stub_page;
    if (fd_start < img_min) img_min = fd_start;
    if (payload_start < img_min) img_min = payload_start;
    UINT64 img_max = stub_end;
    if (fd_end > img_max) img_max = fd_end;
    if (payload_end > img_max) img_max = payload_end;

    UINT64 payload_dst = 0ULL;
    if (!ranges_overlap(img_min, img_max, HES_PAYLOAD_DST_A, HES_PAYLOAD_DST_A + payload_size)) {
        payload_dst = HES_PAYLOAD_DST_A;
    } else if (!ranges_overlap(img_min, img_max, HES_PAYLOAD_DST_B, HES_PAYLOAD_DST_B + payload_size)) {
        payload_dst = HES_PAYLOAD_DST_B;
    } else {
        return exit_with_ascii(ImageHandle, bs, "CHAIN2_PAYLOAD_OVERLAP", 0);
    }

    if (!bs->GetMemoryMap || !bs->AllocatePool || !bs->FreePool || !bs->ExitBootServices) {
        return exit_with_ascii(ImageHandle, bs, "CHAIN2_NO_BS_FN", 0);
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
            return exit_with_ascii(ImageHandle, bs, "CHAIN2_MMAP_PROBE_ERR:", last_st);
        }
        UINTN alloc_size = map_size + desc_size * 8U;
        if (map_buf) {
            bs->FreePool(map_buf);
            map_buf = NULL;
        }
        last_st = bs->AllocatePool(EfiBootServicesData, alloc_size, (VOID **)&map_buf);
        if (EFI_ERROR(last_st) || !map_buf) {
            return exit_with_ascii(ImageHandle, bs, "CHAIN2_ALLOC_ERR:", last_st);
        }
        map_size = alloc_size;
        last_st = bs->GetMemoryMap(&map_size, (EFI_MEMORY_DESCRIPTOR *)map_buf, &map_key, &desc_size, &desc_ver);
        if (EFI_ERROR(last_st)) {
            continue;
        }
        last_st = bs->ExitBootServices(ImageHandle, map_key);
        if (!EFI_ERROR(last_st)) {
            hes_chain_p2_handoff(
                (const VOID *)(UINTN)fd_start,
                HES_FD_DST_BASE,
                fd_size,
                (const VOID *)(UINTN)payload_start,
                payload_dst,
                payload_size
            );
        }
    }

    if (map_buf) {
        bs->FreePool(map_buf);
    }
    return exit_with_ascii(ImageHandle, bs, "CHAIN2_EBS_ERR:", last_st);
}
