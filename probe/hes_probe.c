/*
 * HES-W00 Stage 1 Read-Only UEFI Probe (ARM64 PE/COFF EFI Application)
 *
 * Designed to run purely in RAM via KernelBL (`efi /hes-probe.efi [mode]`).
 * Hardened for KernelBL compatibility:
 *   - ZERO ConOut->OutputString calls (avoids hanging Honor ABL Fastboot)
 *   - ZERO BlockIo / FileSystem / UFS / NVRAM / ResetSystem / ExitBootServices calls
 *   - ZERO SetMode / Blt / raw writes to FrameBufferBase
 *   - ZERO PE base relocations (.reloc empty; no .rdata pointer tables)
 *   - Compact <= 248-char ExitData per subcommand (fits KernelBL 255-CHAR16 buffer)
 *
 * Modes (passed as argument in LoadOptions; default = "gop"):
 *   gop   : CurrentEL, CNTFRQ_EL0, LoadedImage base/sz, GOP framebuffer info
 *   sys   : ST_REV, FW_REV, VENDOR, EL, PC, MIDR, MPIDR, SCTLR/TCR/VBAR/MAIR(or HCR)
 *   tbl   : CFG_TABLES count + FDT/ACPI20/SMBIOS3/MemAttr pointers (no deref)
 *   fdt   : FDT pointer + BE32 magic/totalsize
 *   mmap  : GetMemoryMap count/desc_size/ver + per-type totals
 *   ovlp  : GetMemoryMap entries overlapping UEFI_FD or Display_Reserved
 *   res0..res3 : paginated Loader/Runtime resident ranges (5 per page) + Rtot
 *   conv  : top 6 ConventionalMemory regions >= 16 MiB
 */

#include "uefi_min.h"

#define REPORT_CAP_BYTES   (2048U)
#define EXIT_DATA_MAX_CH   (250U)
#define EXIT_DATA_TRUNC_CH (248U)
#define MAX_CONV_TOP       (6U)
#define RES_PAGE_SIZE      (5U)

/* Known HES-W00 static firmware windows (from xbl_config_a / live FDT) */
#define UEFI_FD_BASE       (0x00000000C6800000ULL)
#define UEFI_FD_END        (0x00000000C6C00000ULL)
#define DISP_RSVD_BASE     (0x00000000FC800000ULL)
#define DISP_RSVD_END      (0x00000000FF300000ULL)

/* Verified SM8850P MDSS/DPU 13.0 MMIO offsets (read-only when "dpu" mode is requested) */
#define MDSS_BASE          (0x0000000009800000ULL)
#define DPU_CTL_BASE       (0x00020000ULL)
#define DPU_CTL_STEP       (0x00001000ULL)
#define DPU_CTL_INTF_ACT   (0x00F4ULL)
#define DPU_CTL_FETCH_ACT  (0x00FCULL)
#define DPU_VIG0_REC0      (0x0002D000ULL)
#define DPU_VIG1_REC0      (0x00036000ULL)
#define DPU_REC_SIZE       (0x0014ULL)
#define DPU_REC_FORMAT     (0x0030ULL)
#define DPU_REC_ADDR       (0x004CULL)
#define DPU_REC_STRIDE     (0x005CULL)
#define DPU_INTF1_BASE     (0x0018F000ULL)
#define DPU_TEAR_EN        (0x0284ULL)
#define DPU_TEAR_AUTOREF   (0x02B4ULL)

static inline UINT32 mmio_rd32(UINT64 addr) {
    UINT32 v = *(volatile UINT32 *)(UINTN)addr;
    __asm__ volatile("dsb ld" ::: "memory");
    return v;
}

/* Minimal freestanding runtime hooks in case clang emits calls at -O2 */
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

typedef struct {
    char  *buf;
    UINTN  len;
    UINTN  cap;
    int    truncated;
} STRBUF;

static void sb_init(STRBUF *sb, char *buf, UINTN cap) {
    sb->buf = buf;
    sb->len = 0;
    sb->cap = cap;
    sb->truncated = 0;
    if (cap > 0) {
        buf[0] = '\0';
    }
}

static void sb_putc(STRBUF *sb, char c) {
    if (sb->len + 1U >= sb->cap) {
        sb->truncated = 1;
        return;
    }
    sb->buf[sb->len++] = c;
    sb->buf[sb->len] = '\0';
}

static void sb_puts(STRBUF *sb, const char *s) {
    if (!s) return;
    while (*s) {
        sb_putc(sb, *s++);
    }
}

static void sb_put_c16_ascii(STRBUF *sb, const CHAR16 *s, UINTN max_chars) {
    if (!s) return;
    for (UINTN i = 0; i < max_chars && s[i] != 0; ++i) {
        CHAR16 ch = s[i];
        sb_putc(sb, (ch >= 0x20 && ch <= 0x7E) ? (char)ch : '?');
    }
}

static void sb_put_hex64(STRBUF *sb, UINT64 val) {
    static const char hex[] = "0123456789abcdef";
    sb_puts(sb, "0x");
    if (val == 0) {
        sb_putc(sb, '0');
        return;
    }
    int started = 0;
    for (int shift = 60; shift >= 0; shift -= 4) {
        UINT8 nib = (UINT8)((val >> shift) & 0xFU);
        if (nib != 0 || started) {
            started = 1;
            sb_putc(sb, hex[nib]);
        }
    }
}

static void sb_put_dec64(STRBUF *sb, UINT64 val) {
    char tmp[24];
    UINTN n = 0;
    if (val == 0) {
        sb_putc(sb, '0');
        return;
    }
    while (val > 0 && n < sizeof(tmp)) {
        tmp[n++] = (char)('0' + (val % 10ULL));
        val /= 10ULL;
    }
    while (n > 0) {
        sb_putc(sb, tmp[--n]);
    }
}

static void sb_put_sz_compact(STRBUF *sb, UINT64 bytes) {
    if (bytes >= (1ULL << 20)) {
        sb_put_dec64(sb, bytes >> 20);
        sb_putc(sb, 'M');
    } else if (bytes >= (1ULL << 10)) {
        sb_put_dec64(sb, bytes >> 10);
        sb_putc(sb, 'K');
    } else {
        sb_put_dec64(sb, bytes);
        sb_putc(sb, 'B');
    }
}

/* No pointer table in .rdata -> avoids all PE DIR64 base relocations */
static void sb_put_mem_type(STRBUF *sb, UINT32 t) {
    if (t == EfiReservedMemoryType)           sb_puts(sb, "R");
    else if (t == EfiLoaderCode)              sb_puts(sb, "LC");
    else if (t == EfiLoaderData)              sb_puts(sb, "LD");
    else if (t == EfiBootServicesCode)        sb_puts(sb, "BC");
    else if (t == EfiBootServicesData)        sb_puts(sb, "BD");
    else if (t == EfiRuntimeServicesCode)     sb_puts(sb, "RC");
    else if (t == EfiRuntimeServicesData)     sb_puts(sb, "RD");
    else if (t == EfiConventionalMemory)      sb_puts(sb, "C");
    else if (t == EfiUnusableMemory)          sb_puts(sb, "U");
    else if (t == EfiACPIReclaimMemory)       sb_puts(sb, "AR");
    else if (t == EfiACPIMemoryNVS)           sb_puts(sb, "AN");
    else if (t == EfiMemoryMappedIO)          sb_puts(sb, "M");
    else if (t == EfiMemoryMappedIOPortSpace) sb_puts(sb, "MP");
    else if (t == EfiPalCode)                 sb_puts(sb, "PL");
    else if (t == EfiPersistentMemory)        sb_puts(sb, "PM");
    else if (t == EfiUnacceptedMemoryType)    sb_puts(sb, "UA");
    else                                      sb_puts(sb, "?");
}

static int guid_eq(const EFI_GUID *a, const EFI_GUID *b) {
    if (a->Data1 != b->Data1 || a->Data2 != b->Data2 || a->Data3 != b->Data3) {
        return 0;
    }
    for (int i = 0; i < 8; ++i) {
        if (a->Data4[i] != b->Data4[i]) {
            return 0;
        }
    }
    return 1;
}

static UINT32 read_be32(const UINT8 *p) {
    return ((UINT32)p[0] << 24) | ((UINT32)p[1] << 16) |
           ((UINT32)p[2] << 8)  | ((UINT32)p[3]);
}

static int is_sep_ch(UINT16 c) {
    return c == 0 || c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '=' || c == ':';
}

/* Dual-encoding LoadOptions token matcher (handles both UTF-16LE and ASCII/UTF-8) */
static int opt_contains(const VOID *opts, UINT32 opts_bytes, const char *tok) {
    if (!opts || opts_bytes == 0 || !tok || tok[0] == '\0') {
        return 0;
    }
    UINTN tlen = 0;
    while (tok[tlen] != '\0') {
        tlen++;
    }

    /* Try UTF-16LE */
    UINTN n16 = (UINTN)(opts_bytes / 2U);
    if (n16 >= tlen) {
        const CHAR16 *s16 = (const CHAR16 *)opts;
        for (UINTN i = 0; i + tlen <= n16; ++i) {
            if (i > 0 && !is_sep_ch(s16[i - 1U])) {
                continue;
            }
            if (i + tlen < n16 && !is_sep_ch(s16[i + tlen])) {
                continue;
            }
            int match = 1;
            for (UINTN j = 0; j < tlen; ++j) {
                CHAR16 c = s16[i + j];
                if (c >= 'A' && c <= 'Z') c = (CHAR16)(c + 32);
                if (c != (CHAR16)((UINT8)tok[j])) {
                    match = 0;
                    break;
                }
            }
            if (match) return 1;
        }
    }

    /* Fallback: UTF-8 / ASCII */
    if ((UINTN)opts_bytes >= tlen) {
        const UINT8 *s8 = (const UINT8 *)opts;
        for (UINTN i = 0; i + tlen <= (UINTN)opts_bytes; ++i) {
            if (i > 0 && !is_sep_ch(s8[i - 1U])) {
                continue;
            }
            if (i + tlen < (UINTN)opts_bytes && !is_sep_ch(s8[i + tlen])) {
                continue;
            }
            int match = 1;
            for (UINTN j = 0; j < tlen; ++j) {
                UINT8 c = s8[i + j];
                if (c >= 'A' && c <= 'Z') c = (UINT8)(c + 32);
                if (c != (UINT8)tok[j]) {
                    match = 0;
                    break;
                }
            }
            if (match) return 1;
        }
    }
    return 0;
}

static inline UINT64 read_current_el(void) {
    UINT64 v;
    __asm__ volatile("mrs %0, CurrentEL" : "=r"(v));
    return v;
}

static inline UINT64 read_cntfrq_el0(void) {
    UINT64 v;
    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(v));
    return v;
}

static inline UINT64 read_midr_el1(void) {
    UINT64 v;
    __asm__ volatile("mrs %0, MIDR_EL1" : "=r"(v));
    return v;
}

static inline UINT64 read_mpidr_el1(void) {
    UINT64 v;
    __asm__ volatile("mrs %0, MPIDR_EL1" : "=r"(v));
    return v;
}

static inline UINT64 read_sctlr_el1(void) {
    UINT64 v;
    __asm__ volatile("mrs %0, SCTLR_EL1" : "=r"(v));
    return v;
}

static inline UINT64 read_tcr_el1(void) {
    UINT64 v;
    __asm__ volatile("mrs %0, TCR_EL1" : "=r"(v));
    return v;
}

static inline UINT64 read_vbar_el1(void) {
    UINT64 v;
    __asm__ volatile("mrs %0, VBAR_EL1" : "=r"(v));
    return v;
}

static inline UINT64 read_mair_el1(void) {
    UINT64 v;
    __asm__ volatile("mrs %0, MAIR_EL1" : "=r"(v));
    return v;
}

static inline UINT64 read_sctlr_el2(void) {
    UINT64 v;
    __asm__ volatile("mrs %0, SCTLR_EL2" : "=r"(v));
    return v;
}

static inline UINT64 read_tcr_el2(void) {
    UINT64 v;
    __asm__ volatile("mrs %0, TCR_EL2" : "=r"(v));
    return v;
}

static inline UINT64 read_vbar_el2(void) {
    UINT64 v;
    __asm__ volatile("mrs %0, VBAR_EL2" : "=r"(v));
    return v;
}

static inline UINT64 read_hcr_el2(void) {
    UINT64 v;
    __asm__ volatile("mrs %0, HCR_EL2" : "=r"(v));
    return v;
}

static inline UINT64 read_self_pc(void) {
    UINT64 pc;
    __asm__ volatile("adr %0, ." : "=r"(pc));
    return pc;
}

static void print_gop_compact(STRBUF *sb, UINTN idx, EFI_GRAPHICS_OUTPUT_PROTOCOL *gop) {
    sb_puts(sb, "G");
    sb_put_dec64(sb, idx);
    if (!gop || !gop->Mode) {
        sb_puts(sb, "=nomode ");
        return;
    }
    EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE *m = gop->Mode;
    sb_puts(sb, " m=");
    sb_put_dec64(sb, m->Mode);
    sb_putc(sb, '/');
    sb_put_dec64(sb, m->MaxMode);
    sb_puts(sb, " fb=");
    sb_put_hex64(sb, m->FrameBufferBase);
    sb_puts(sb, " sz=");
    sb_put_hex64(sb, m->FrameBufferSize);
    if (m->Info) {
        sb_putc(sb, ' ');
        sb_put_dec64(sb, m->Info->HorizontalResolution);
        sb_putc(sb, 'x');
        sb_put_dec64(sb, m->Info->VerticalResolution);
        sb_puts(sb, " s=");
        sb_put_dec64(sb, m->Info->PixelsPerScanLine);
        sb_puts(sb, " f=");
        sb_put_dec64(sb, (UINT64)m->Info->PixelFormat);
        if (m->Info->PixelFormat == PixelBitMask) {
            sb_puts(sb, " mk=");
            sb_put_hex64(sb, m->Info->PixelInformation.RedMask);
            sb_putc(sb, ',');
            sb_put_hex64(sb, m->Info->PixelInformation.GreenMask);
            sb_putc(sb, ',');
            sb_put_hex64(sb, m->Info->PixelInformation.BlueMask);
        }
    }
    sb_putc(sb, ' ');
}

static void mode_gop(STRBUF *sb, EFI_BOOT_SERVICES *bs, EFI_LOADED_IMAGE_PROTOCOL *li) {
    UINT64 el = (read_current_el() >> 2) & 3ULL;
    sb_puts(sb, "EL=");
    sb_put_dec64(sb, el);
    sb_puts(sb, " F=");
    sb_put_dec64(sb, read_cntfrq_el0());
    if (li) {
        sb_puts(sb, " IMG=");
        sb_put_hex64(sb, (UINT64)(UINTN)li->ImageBase);
        sb_putc(sb, '+');
        sb_put_hex64(sb, li->ImageSize);
    }
    sb_putc(sb, ' ');

    if (!bs->LocateProtocol) {
        sb_puts(sb, "GOP=noLocate");
        return;
    }
    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = NULL;
    EFI_STATUS st = bs->LocateProtocol((EFI_GUID *)&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&gop);
    if (!EFI_ERROR(st) && gop) {
        print_gop_compact(sb, 0, gop);
        return;
    }

    if (!bs->LocateHandleBuffer || !bs->HandleProtocol) {
        sb_puts(sb, "GOP=err:");
        sb_put_hex64(sb, st);
        return;
    }
    EFI_HANDLE *handles = NULL;
    UINTN count = 0;
    st = bs->LocateHandleBuffer(ByProtocol, (EFI_GUID *)&gEfiGraphicsOutputProtocolGuid, NULL, &count, &handles);
    if (!EFI_ERROR(st) && handles && count > 0) {
        for (UINTN i = 0; i < count && i < 4U; ++i) {
            EFI_GRAPHICS_OUTPUT_PROTOCOL *hg = NULL;
            EFI_STATUS hst = bs->HandleProtocol(handles[i], (EFI_GUID *)&gEfiGraphicsOutputProtocolGuid, (VOID **)&hg);
            if (!EFI_ERROR(hst) && hg) {
                print_gop_compact(sb, i, hg);
            }
        }
        if (bs->FreePool) {
            bs->FreePool(handles);
        }
        return;
    }
    if (!EFI_ERROR(st) && handles && bs->FreePool) {
        bs->FreePool(handles);
    }
    sb_puts(sb, "GOP=err:");
    sb_put_hex64(sb, st);
}

static void mode_sys(STRBUF *sb, EFI_SYSTEM_TABLE *st) {
    UINT64 el = (read_current_el() >> 2) & 3ULL;
    sb_puts(sb, "ST=");
    sb_put_hex64(sb, st->Hdr.Revision);
    sb_puts(sb, " FW=");
    sb_put_hex64(sb, st->FirmwareRevision);
    if (st->FirmwareVendor) {
        sb_puts(sb, " V=");
        sb_put_c16_ascii(sb, st->FirmwareVendor, 24U);
    }
    sb_puts(sb, " EL=");
    sb_put_dec64(sb, el);
    sb_puts(sb, " PC=");
    sb_put_hex64(sb, read_self_pc());
    if (el == 1ULL || el == 2ULL) {
        sb_puts(sb, " MIDR=");
        sb_put_hex64(sb, read_midr_el1());
        sb_puts(sb, " MPIDR=");
        sb_put_hex64(sb, read_mpidr_el1());
    }
    if (el == 1ULL) {
        sb_puts(sb, " S1=");
        sb_put_hex64(sb, read_sctlr_el1());
        sb_puts(sb, " T1=");
        sb_put_hex64(sb, read_tcr_el1());
        sb_puts(sb, " V1=");
        sb_put_hex64(sb, read_vbar_el1());
        sb_puts(sb, " M1=");
        sb_put_hex64(sb, read_mair_el1());
    } else if (el == 2ULL) {
        sb_puts(sb, " S2=");
        sb_put_hex64(sb, read_sctlr_el2());
        sb_puts(sb, " T2=");
        sb_put_hex64(sb, read_tcr_el2());
        sb_puts(sb, " V2=");
        sb_put_hex64(sb, read_vbar_el2());
        sb_puts(sb, " H2=");
        sb_put_hex64(sb, read_hcr_el2());
    }
}

static void mode_tbl(STRBUF *sb, EFI_SYSTEM_TABLE *st) {
    sb_puts(sb, "TBL n=");
    sb_put_dec64(sb, st->NumberOfTableEntries);
    if (!st->ConfigurationTable || st->NumberOfTableEntries == 0) {
        return;
    }
    for (UINTN i = 0; i < st->NumberOfTableEntries && i < 256U; ++i) {
        const EFI_CONFIGURATION_TABLE *ct = &st->ConfigurationTable[i];
        if (guid_eq(&ct->VendorGuid, &gEfiDtbTableGuid)) {
            sb_puts(sb, " FDT=");
            sb_put_hex64(sb, (UINT64)(UINTN)ct->VendorTable);
        } else if (guid_eq(&ct->VendorGuid, &gEfiAcpi20TableGuid)) {
            sb_puts(sb, " ACPI20=");
            sb_put_hex64(sb, (UINT64)(UINTN)ct->VendorTable);
        } else if (guid_eq(&ct->VendorGuid, &gSmbios3TableGuid)) {
            sb_puts(sb, " SMBIOS3=");
            sb_put_hex64(sb, (UINT64)(UINTN)ct->VendorTable);
        } else if (guid_eq(&ct->VendorGuid, &gEfiMemoryAttributesTableGuid)) {
            sb_puts(sb, " MemAttr=");
            sb_put_hex64(sb, (UINT64)(UINTN)ct->VendorTable);
        }
    }
}

static void mode_fdt(STRBUF *sb, EFI_SYSTEM_TABLE *st) {
    if (!st->ConfigurationTable || st->NumberOfTableEntries == 0) {
        sb_puts(sb, "FDT=none");
        return;
    }
    for (UINTN i = 0; i < st->NumberOfTableEntries && i < 256U; ++i) {
        const EFI_CONFIGURATION_TABLE *ct = &st->ConfigurationTable[i];
        if (guid_eq(&ct->VendorGuid, &gEfiDtbTableGuid)) {
            sb_puts(sb, "FDT=");
            sb_put_hex64(sb, (UINT64)(UINTN)ct->VendorTable);
            if (ct->VendorTable) {
                const UINT8 *p = (const UINT8 *)ct->VendorTable;
                UINT32 magic = read_be32(p);
                UINT32 tsz = read_be32(p + 4);
                sb_puts(sb, " mag=");
                sb_put_hex64(sb, magic);
                if (magic == 0xD00DFEEDU) {
                    sb_puts(sb, " sz=");
                    sb_put_hex64(sb, tsz);
                }
            }
            return;
        }
    }
    sb_puts(sb, "FDT=notfound");
}

typedef struct {
    UINT64 start;
    UINT64 size;
} MEM_RANGE;

static int ranges_overlap(UINT64 a_start, UINT64 a_end, UINT64 b_start, UINT64 b_end) {
    return (a_start < b_end) && (b_start < a_end);
}

static UINT8 *fetch_memmap(STRBUF *sb, EFI_BOOT_SERVICES *bs, UINTN *out_count, UINTN *out_dsz, UINT32 *out_ver) {
    if (!bs->GetMemoryMap || !bs->AllocatePool || !bs->FreePool) {
        sb_puts(sb, "MMAP=noFn");
        return NULL;
    }
    UINTN map_size = 0;
    UINTN map_key = 0;
    UINTN desc_size = 0;
    UINT32 desc_ver = 0;
    UINT8 *map_buf = NULL;
    UINTN alloc_size = 0;
    EFI_STATUS st = bs->GetMemoryMap(&map_size, NULL, &map_key, &desc_size, &desc_ver);
    if (st != EFI_BUFFER_TOO_SMALL || desc_size == 0) {
        sb_puts(sb, "MMAP=probe_err:");
        sb_put_hex64(sb, st);
        return NULL;
    }

    for (int attempt = 0; attempt < 4; ++attempt) {
        alloc_size = map_size + desc_size * 8U;
        if (map_buf) {
            bs->FreePool(map_buf);
            map_buf = NULL;
        }
        st = bs->AllocatePool(EfiBootServicesData, alloc_size, (VOID **)&map_buf);
        if (EFI_ERROR(st) || !map_buf) {
            sb_puts(sb, "MMAP=alloc_err:");
            sb_put_hex64(sb, st);
            return NULL;
        }
        map_size = alloc_size;
        st = bs->GetMemoryMap(&map_size, (EFI_MEMORY_DESCRIPTOR *)map_buf, &map_key, &desc_size, &desc_ver);
        if (!EFI_ERROR(st)) {
            break;
        }
        if (st != EFI_BUFFER_TOO_SMALL) {
            bs->FreePool(map_buf);
            sb_puts(sb, "MMAP=err:");
            sb_put_hex64(sb, st);
            return NULL;
        }
    }
    if (EFI_ERROR(st) || desc_size < 40U) {
        if (map_buf) bs->FreePool(map_buf);
        sb_puts(sb, "MMAP=retry_fail");
        return NULL;
    }
    *out_count = map_size / desc_size;
    *out_dsz = desc_size;
    *out_ver = desc_ver;
    return map_buf;
}

static void mode_mmap(STRBUF *sb, EFI_BOOT_SERVICES *bs) {
    UINTN count = 0, desc_size = 0;
    UINT32 desc_ver = 0;
    UINT8 *map_buf = fetch_memmap(sb, bs, &count, &desc_size, &desc_ver);
    if (!map_buf) return;

    UINT64 type_pages[EfiMaxMemoryType];
    for (UINTN i = 0; i < EfiMaxMemoryType; ++i) {
        type_pages[i] = 0;
    }
    for (UINTN i = 0; i < count; ++i) {
        const EFI_MEMORY_DESCRIPTOR *d = (const EFI_MEMORY_DESCRIPTOR *)(map_buf + i * desc_size);
        if (d->NumberOfPages > (0xFFFFFFFFFFFFFFFFULL >> 12)) continue;
        if (d->Type < EfiMaxMemoryType) {
            type_pages[d->Type] += d->NumberOfPages;
        }
    }

    sb_puts(sb, "MMAP n=");
    sb_put_dec64(sb, count);
    sb_puts(sb, " dsz=");
    sb_put_dec64(sb, desc_size);
    sb_puts(sb, " v=");
    sb_put_dec64(sb, desc_ver);
    for (UINT32 t = 0; t < EfiMaxMemoryType; ++t) {
        if (type_pages[t] > 0) {
            sb_putc(sb, ' ');
            sb_put_mem_type(sb, t);
            sb_putc(sb, '=');
            sb_put_sz_compact(sb, type_pages[t] << 12);
        }
    }
    bs->FreePool(map_buf);
}

static void mode_ovlp(STRBUF *sb, EFI_BOOT_SERVICES *bs) {
    UINTN count = 0, desc_size = 0;
    UINT32 desc_ver = 0;
    UINT8 *map_buf = fetch_memmap(sb, bs, &count, &desc_size, &desc_ver);
    if (!map_buf) return;

    UINTN hits = 0;
    sb_puts(sb, "OVLP");
    for (UINTN i = 0; i < count; ++i) {
        const EFI_MEMORY_DESCRIPTOR *d = (const EFI_MEMORY_DESCRIPTOR *)(map_buf + i * desc_size);
        if (d->NumberOfPages > (0xFFFFFFFFFFFFFFFFULL >> 12)) continue;
        UINT64 size = d->NumberOfPages << 12;
        UINT64 end = d->PhysicalStart + size;
        if (end < d->PhysicalStart) continue;
        int hit_fd = ranges_overlap(d->PhysicalStart, end, UEFI_FD_BASE, UEFI_FD_END);
        int hit_dp = ranges_overlap(d->PhysicalStart, end, DISP_RSVD_BASE, DISP_RSVD_END);
        if (hit_fd || hit_dp) {
            hits++;
            sb_puts(sb, hit_fd ? " FD:" : " DP:");
            sb_put_mem_type(sb, d->Type);
            sb_putc(sb, ':');
            sb_put_hex64(sb, d->PhysicalStart);
            sb_putc(sb, '+');
            sb_put_hex64(sb, size);
        }
    }
    if (hits == 0) {
        sb_puts(sb, "=none");
    }
    bs->FreePool(map_buf);
}

static void mode_res(STRBUF *sb, EFI_BOOT_SERVICES *bs, UINTN page) {
    UINTN count = 0, desc_size = 0;
    UINT32 desc_ver = 0;
    UINT8 *map_buf = fetch_memmap(sb, bs, &count, &desc_size, &desc_ver);
    if (!map_buf) return;

    UINTN start_idx = page * RES_PAGE_SIZE;
    UINTN end_idx = start_idx + RES_PAGE_SIZE;
    UINTN total = 0;

    sb_puts(sb, "R");
    sb_put_dec64(sb, page);
    sb_putc(sb, ' ');
    for (UINTN i = 0; i < count; ++i) {
        const EFI_MEMORY_DESCRIPTOR *d = (const EFI_MEMORY_DESCRIPTOR *)(map_buf + i * desc_size);
        if (d->Type == EfiLoaderCode || d->Type == EfiLoaderData ||
            d->Type == EfiRuntimeServicesCode || d->Type == EfiRuntimeServicesData) {
            if (d->NumberOfPages > (0xFFFFFFFFFFFFFFFFULL >> 12)) continue;
            if (total >= start_idx && total < end_idx) {
                UINT64 size = d->NumberOfPages << 12;
                sb_put_mem_type(sb, d->Type);
                sb_putc(sb, ':');
                sb_put_hex64(sb, d->PhysicalStart);
                sb_putc(sb, '+');
                sb_put_hex64(sb, size);
                sb_putc(sb, ' ');
            }
            total++;
        }
    }
    sb_puts(sb, "Rtot=");
    sb_put_dec64(sb, total);
    bs->FreePool(map_buf);
}

static void sb_put_vig(STRBUF *sb, const char *tag, UINT64 vig_off) {
    UINT64 b = MDSS_BASE + vig_off;
    sb_puts(sb, tag);
    sb_put_hex64(sb, mmio_rd32(b + DPU_REC_SIZE));
    sb_putc(sb, ',');
    sb_put_hex64(sb, mmio_rd32(b + DPU_REC_FORMAT));
    sb_putc(sb, ',');
    sb_put_hex64(sb, mmio_rd32(b + DPU_REC_ADDR));
    sb_putc(sb, ',');
    sb_put_hex64(sb, mmio_rd32(b + DPU_REC_STRIDE));
    sb_putc(sb, ' ');
}

static void mode_dpu(STRBUF *sb) {
    sb_puts(sb, "DPU ");
    sb_put_vig(sb, "V0=", DPU_VIG0_REC0);
    sb_put_vig(sb, "V1=", DPU_VIG1_REC0);
    UINTN shown = 0;
    for (UINTN i = 0; i < 4U && shown < 2U; ++i) {
        UINT64 cb = MDSS_BASE + DPU_CTL_BASE + (UINT64)i * DPU_CTL_STEP;
        UINT32 ia = mmio_rd32(cb + DPU_CTL_INTF_ACT);
        UINT32 fa = mmio_rd32(cb + DPU_CTL_FETCH_ACT);
        if (ia != 0 || fa != 0) {
            sb_putc(sb, 'C');
            sb_put_dec64(sb, i);
            sb_putc(sb, '=');
            sb_put_hex64(sb, ia);
            sb_putc(sb, ',');
            sb_put_hex64(sb, fa);
            sb_putc(sb, ' ');
            shown++;
        }
    }
    UINT64 i1 = MDSS_BASE + DPU_INTF1_BASE;
    sb_puts(sb, "I1=");
    sb_put_hex64(sb, mmio_rd32(i1 + DPU_TEAR_EN));
    sb_putc(sb, ',');
    sb_put_hex64(sb, mmio_rd32(i1 + DPU_TEAR_AUTOREF));
}

static void mode_conv(STRBUF *sb, EFI_BOOT_SERVICES *bs) {
    UINTN count = 0, desc_size = 0;
    UINT32 desc_ver = 0;
    UINT8 *map_buf = fetch_memmap(sb, bs, &count, &desc_size, &desc_ver);
    if (!map_buf) return;

    MEM_RANGE top_conv[MAX_CONV_TOP];
    for (UINTN i = 0; i < MAX_CONV_TOP; ++i) {
        top_conv[i].start = 0;
        top_conv[i].size = 0;
    }

    for (UINTN i = 0; i < count; ++i) {
        const EFI_MEMORY_DESCRIPTOR *d = (const EFI_MEMORY_DESCRIPTOR *)(map_buf + i * desc_size);
        if (d->NumberOfPages > (0xFFFFFFFFFFFFFFFFULL >> 12)) continue;
        UINT64 size = d->NumberOfPages << 12;
        if (d->Type == EfiConventionalMemory && size >= (16ULL << 20)) {
            for (UINTN k = 0; k < MAX_CONV_TOP; ++k) {
                if (size > top_conv[k].size) {
                    for (UINTN j = MAX_CONV_TOP - 1U; j > k; --j) {
                        top_conv[j] = top_conv[j - 1U];
                    }
                    top_conv[k].start = d->PhysicalStart;
                    top_conv[k].size = size;
                    break;
                }
            }
        }
    }

    sb_puts(sb, "CV");
    for (UINTN k = 0; k < MAX_CONV_TOP; ++k) {
        if (top_conv[k].size == 0) break;
        sb_putc(sb, ' ');
        sb_put_hex64(sb, top_conv[k].start);
        sb_putc(sb, '+');
        sb_put_hex64(sb, top_conv[k].size);
        sb_putc(sb, '(');
        sb_put_sz_compact(sb, top_conv[k].size);
        sb_putc(sb, ')');
    }
    bs->FreePool(map_buf);
}

EFI_STATUS EFIAPI efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable) {
    if (!SystemTable || !SystemTable->BootServices) {
        return EFI_NOT_FOUND;
    }
    EFI_BOOT_SERVICES *bs = SystemTable->BootServices;
    if (!bs->AllocatePool || !bs->FreePool) {
        return EFI_NOT_FOUND;
    }

    char *raw = NULL;
    EFI_STATUS st = bs->AllocatePool(EfiBootServicesData, REPORT_CAP_BYTES, (VOID **)&raw);
    if (EFI_ERROR(st) || !raw) {
        return EFI_ERROR(st) ? st : EFI_NOT_FOUND;
    }

    STRBUF sb;
    sb_init(&sb, raw, REPORT_CAP_BYTES);

    EFI_LOADED_IMAGE_PROTOCOL *li = NULL;
    if (bs->HandleProtocol) {
        EFI_STATUS lst = bs->HandleProtocol(
            ImageHandle,
            (EFI_GUID *)&gEfiLoadedImageProtocolGuid,
            (VOID **)&li
        );
        if (EFI_ERROR(lst)) {
            li = NULL;
        }
    }

    const VOID *opts = li ? li->LoadOptions : NULL;
    UINT32 opts_sz = li ? li->LoadOptionsSize : 0U;

    if (opt_contains(opts, opts_sz, "sys")) {
        mode_sys(&sb, SystemTable);
    } else if (opt_contains(opts, opts_sz, "tbl")) {
        mode_tbl(&sb, SystemTable);
    } else if (opt_contains(opts, opts_sz, "fdt")) {
        mode_fdt(&sb, SystemTable);
    } else if (opt_contains(opts, opts_sz, "mmap")) {
        mode_mmap(&sb, bs);
    } else if (opt_contains(opts, opts_sz, "ovlp")) {
        mode_ovlp(&sb, bs);
    } else if (opt_contains(opts, opts_sz, "res0")) {
        mode_res(&sb, bs, 0U);
    } else if (opt_contains(opts, opts_sz, "res1")) {
        mode_res(&sb, bs, 1U);
    } else if (opt_contains(opts, opts_sz, "res2")) {
        mode_res(&sb, bs, 2U);
    } else if (opt_contains(opts, opts_sz, "res3")) {
        mode_res(&sb, bs, 3U);
    } else if (opt_contains(opts, opts_sz, "conv")) {
        mode_conv(&sb, bs);
    } else if (opt_contains(opts, opts_sz, "dpu")) {
        mode_dpu(&sb);
    } else {
        /* Default / "gop" */
        mode_gop(&sb, bs, li);
    }

    UINTN copy_chars = sb.len;
    int mark_trunc = sb.truncated;
    if (copy_chars > EXIT_DATA_TRUNC_CH) {
        copy_chars = EXIT_DATA_TRUNC_CH;
        mark_trunc = 1;
    }
    /* Trim trailing space for cleaner output */
    while (copy_chars > 0 && sb.buf[copy_chars - 1U] == ' ') {
        copy_chars--;
    }

    UINTN total_chars = copy_chars + (mark_trunc ? 1U : 0U);
    if (total_chars >= EXIT_DATA_MAX_CH) {
        total_chars = EXIT_DATA_MAX_CH - 1U;
        copy_chars = total_chars - (mark_trunc ? 1U : 0U);
    }

    CHAR16 *exit_data = NULL;
    UINTN exit_bytes = (total_chars + 1U) * sizeof(CHAR16);
    st = bs->AllocatePool(EfiBootServicesData, exit_bytes, (VOID **)&exit_data);
    if (!EFI_ERROR(st) && exit_data) {
        for (UINTN i = 0; i < copy_chars; ++i) {
            exit_data[i] = (CHAR16)((UINT8)sb.buf[i]);
        }
        if (mark_trunc) {
            exit_data[copy_chars] = (CHAR16)'~';
        }
        exit_data[total_chars] = 0;
    } else {
        exit_data = NULL;
        exit_bytes = 0;
    }

    bs->FreePool(raw);

    if (bs->Exit && exit_data) {
        bs->Exit(ImageHandle, EFI_SUCCESS, exit_bytes, exit_data);
    }
    return EFI_SUCCESS;
}
