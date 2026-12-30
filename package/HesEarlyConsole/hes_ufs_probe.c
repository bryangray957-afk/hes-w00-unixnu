/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Honor WIN Tablet (HES-W00 / SM8850P) 100% Read-Only UFS 4.x & GPT Probe.
 *
 * Strictly read-only on all user LUs:
 *   - NEVER writes GCC clock registers.
 *   - NEVER touches USB SID 0x40 or any foreign SMMU context bank.
 *   - Well-known UFS Device LU 0xD0 receives ONLY one power-state
 *     START STOP UNIT (0x1B, PC=1 ACTIVE, zero data) to wake the device
 *     from UEFI UFS-PowerDown (matching UniXNU-baldur NativeUfs.cpp).
 *   - LUN 0 ONLY receives SCSI TEST UNIT READY (0x00), INQUIRY (0x12),
 *     READ CAPACITY(10) (0x25), and READ(10) (0x28) with device-to-host DMA.
 *   - NO write opcodes and NO host-to-device data direction exist in this file.
 *   - Never panics on failure; logs HES_UFS lines cleanly and stops UTRL.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <kern/misc_protos.h>
#include <pexpert/pexpert.h>
#include <vm/pmap.h>

extern vm_offset_t ml_io_map (vm_offset_t phys_addr, vm_size_t size);
extern vm_offset_t ml_static_vtop (vm_offset_t vaddr);

/* Verified live HES-W00 fdt.dtb addresses (SM8850P / kaanapali) */
#define HES_UFS_GCC_PAGE_PA       0x00177000ULL
#define HES_UFS_GCC_PAGE_SIZE     0x1000U
#define HES_UFS_HC_PA             0x01D84000ULL
#define HES_UFS_HC_SIZE           0x3000U
#define HES_UFS_SMMU_PA           0x15000000ULL
#define HES_UFS_SMMU_SIZE         0x200000U
#define HES_UFS_SID               0x60U

/* SM8850P GCC UFS branch/GDSCR offsets relative to 0x00177000 (read-only) */
#define GCC_OFF_GDSCR             0x004U
#define GCC_OFF_AXI               0x018U
#define GCC_OFF_AHB               0x028U
#define GCC_OFF_UNIPRO            0x06CU
#define GCC_OFF_ICE               0x07CU
#define GCC_OFF_PHY_AUX           0x0BCU
#define GCC_OFF_AGGRE             0x0F0U

/* UFSHCI registers */
#define UFS_REG_CAP               0x00U
#define UFS_REG_VER               0x08U
#define UFS_REG_AHIT              0x18U
#define UFS_REG_IS                0x20U
#define UFS_REG_IE                0x24U
#define UFS_REG_HCS               0x30U
#define UFS_REG_HCE               0x34U
#define UFS_REG_IACR              0x4CU
#define UFS_REG_UTRLBA            0x50U
#define UFS_REG_UTRLBAU           0x54U
#define UFS_REG_UTRLDBR           0x58U
#define UFS_REG_UTRLRSR           0x60U
#define UFS_REG_UTMRLDBR          0x78U
#define UFS_REG_UICCMD            0x90U
#define UFS_REG_UICCMDARG1        0x94U
#define UFS_REG_UICCMDARG2        0x98U
#define UFS_REG_UICCMDARG3        0x9CU
#define UFS_REG_MCQCFG            0x300U

#define UFS_FATAL_IS              (0x00030000U | 0x00000800U | 0x00000080U)

/* SMMUv2 registers */
#define SMMU_SMR(i)               (0x800U + 4U * (i))
#define SMMU_S2CR(i)              (0xC00U + 4U * (i))
#define SMMU_CBAR(i)              (0x1000U + 4U * (i))
#define SMMU_CBA2R(i)             (0x1800U + 4U * (i))
#define SMMU_SCTLR(pages, b)      (((pages) + (b)) * 4096U)
#define SMMU_BYPASS_CBAR          0x10000U

/* Single-slot DMA layout (16 KiB contiguous, 4 KiB aligned) */
#define UFS_DMA_BYTES             16384U
#define UFS_UCD_OFF               4096U
#define UFS_RSP_OFF               512U
#define UFS_PRDT_OFF              1024U
#define UFS_DATA_OFF              8192U
#define UFS_SECTOR_BYTES          4096U

#define UFS_DIR_NONE              0U
#define UFS_DIR_FROM_DEVICE       2U

static uint8_t ufs_dma[UFS_DMA_BYTES] __attribute__((aligned(4096)));
static uint32_t ufs_probed;
static uint8_t ufs_tag = 1U;
static uint64_t ufs_freq;

static uint64_t
ufs_ticks (void)
{
  uint64_t v;
  __asm__ volatile ("isb\n\tmrs %0, cntvct_el0" : "=r" (v));
  return v;
}

static uint32_t
mmio_rd (uintptr_t base, uint32_t off)
{
  uint32_t v = *(volatile uint32_t *)(base + off);
  __asm__ volatile ("dmb oshld" ::: "memory");
  return v;
}

static void
mmio_wr (uintptr_t base, uint32_t off, uint32_t v)
{
  __asm__ volatile ("str %w0, [%1]\n\tdsb sy" :: "r" (v), "r" (base + off) : "memory");
}

static void
cache_civac (const void *ptr, size_t len)
{
  uintptr_t p = (uintptr_t)ptr & ~(uintptr_t)63U;
  uintptr_t end = ((uintptr_t)ptr + len + 63U) & ~(uintptr_t)63U;
  while (p < end) {
    __asm__ volatile ("dc civac, %0" :: "r" (p) : "memory");
    p += 64U;
  }
  __asm__ volatile ("dsb sy" ::: "memory");
}

static bool
wait_reg_mask (uintptr_t hc, uint32_t off, uint32_t mask, uint32_t want, uint32_t timeout_ms)
{
  uint64_t end = ufs_ticks () + ((uint64_t)timeout_ms * ufs_freq) / 1000ULL;
  while (ufs_ticks () < end) {
    if ((mmio_rd (hc, off) & mask) == want) {
      return true;
    }
    __asm__ volatile ("yield");
  }
  return (mmio_rd (hc, off) & mask) == want;
}

static void
ufs_delay_ms (uint32_t ms)
{
  uint64_t end = ufs_ticks () + ((uint64_t)ms * ufs_freq) / 1000ULL;
  while (ufs_ticks () < end) {
    __asm__ volatile ("yield");
  }
}

static uint32_t
le32 (const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t
le64 (const uint8_t *p)
{
  return (uint64_t)le32 (p) | ((uint64_t)le32 (p + 4) << 32);
}

static uint32_t
be32 (const uint8_t *p)
{
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint32_t
gpt_crc32 (const uint8_t *data, size_t len, bool is_hdr)
{
  uint32_t crc = 0xFFFFFFFFU;
  for (size_t i = 0; i < len; i++) {
    uint8_t b = (is_hdr && i >= 16U && i < 20U) ? 0U : data[i];
    crc ^= b;
    for (unsigned bit = 0; bit < 8U; bit++) {
      crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
    }
  }
  return ~crc;
}

static bool
utf16_name_eq (const uint8_t *ent_name, const char *ascii)
{
  for (size_t i = 0; i < 36U; i++) {
    uint8_t c = (uint8_t)ascii[i];
    if (ent_name[i * 2U] != c || ent_name[i * 2U + 1U] != 0U) {
      return false;
    }
    if (c == 0U) {
      return true;
    }
  }
  return false;
}

static bool
branch_on (uint32_t val)
{
  return (val & 3U) != 0U && (!(val & 0x80000000U) || (val & 2U) != 0U);
}

static uint32_t
smmu_addr_bits (uint32_t code)
{
  static const uint8_t bits[] = { 32, 36, 40, 42, 44, 48 };
  return code < 6U ? (uint32_t)bits[code] : 0U;
}

/* Safely reuse or claim a VA64 bypass bank for UFS SID 0x60 only. */
static const char *
ufs_smmu_prepare (uintptr_t smmu, uint64_t dma_pa, uint64_t dma_len)
{
  uint32_t cr0 = mmio_rd (smmu, 0x00U);
  uint32_t id0 = mmio_rd (smmu, 0x20U);
  uint32_t id1 = mmio_rd (smmu, 0x24U);
  uint32_t id2 = mmio_rd (smmu, 0x28U);
  uint32_t streams = id0 & 0xFFU;
  uint32_t banks = id1 & 0xFFU;
  uint32_t stage2 = (id1 >> 16) & 0xFFU;
  uint32_t pages = 1U << (((id1 >> 28) & 7U) + 1U);
  uint32_t i, slot = 0xFFFFFFFFU, free_slot = 0xFFFFFFFFU, matches = 0U;
  uint32_t smr_cur = 0U, s2cr_cur = 0U, bank = 0xFFFFFFFFU;
  uint8_t used[128];

  printf ("HES_UFS: smmu cr0=0x%08x id0=0x%08x id1=0x%08x id2=0x%08x streams=%u banks=%u pages=%u\n",
          cr0, id0, id1, id2, streams, banks, pages);

  if ((cr0 & 9U) != 0U || (id0 & 0x48000000U) != 0x48000000U || (id2 & 0x1000U) == 0U ||
      (id1 & 0x80000000U) != 0U || streams == 0U || banks < 2U || banks > sizeof (used) ||
      stage2 > banks || (pages + banks) * 4096U > HES_UFS_SMMU_SIZE) {
    return "smmu-geom";
  }
  if (streams > 128U) {
    streams = 128U;
  }
  for (uint32_t shift = 0; shift <= 8U; shift += 4U) {
    uint32_t bits = smmu_addr_bits ((id2 >> shift) & 0xFU);
    if (bits == 0U || dma_pa >= (1ULL << bits) || dma_len > (1ULL << bits) - dma_pa) {
      return "smmu-width";
    }
  }

  for (i = 0; i < streams; i++) {
    uint32_t v = mmio_rd (smmu, SMMU_SMR (i));
    if ((v & 0x80000000U) == 0U) {
      if (free_slot == 0xFFFFFFFFU) {
        free_slot = i;
      }
      continue;
    }
    uint32_t mask = (v >> 16) & 0x7FFFU;
    if ((((v ^ HES_UFS_SID) & 0xFFFFU) & ~mask) != 0U) {
      continue;
    }
    matches++;
    slot = i;
    smr_cur = v;
    s2cr_cur = mmio_rd (smmu, SMMU_S2CR (i));
  }

  if (matches == 1U) {
    uint32_t type = (s2cr_cur >> 16) & 3U;
    uint32_t cur_bank = s2cr_cur & 0xFFU;
    uint32_t cbar = (cur_bank < banks) ? mmio_rd (smmu, SMMU_CBAR (cur_bank)) : 0U;
    uint32_t cba2r = (cur_bank < banks) ? mmio_rd (smmu, SMMU_CBA2R (cur_bank)) : 0U;
    uint32_t sctlr = (cur_bank < banks) ? mmio_rd (smmu, SMMU_SCTLR (pages, cur_bank)) : 0U;
    printf ("HES_UFS: sid=0x60 pre slot=%u smr=0x%08x s2cr=0x%08x bank=%u cbar=0x%08x cba2r=0x%08x sctlr=0x%08x\n",
            slot, smr_cur, s2cr_cur, cur_bank, cbar, cba2r, sctlr);
    if (((smr_cur >> 16) & 0x7FFFU) != 0U) {
      return "smmu-shared-mask";
    }
    if (type == 1U) {
      printf ("HES_UFS: sid=0x60 reuse TYPE=BYPASS slot=%u\n", slot);
      return NULL;
    }
    if (type == 0U && cur_bank >= stage2 && cur_bank < banks &&
        ((cbar >> 16) & 3U) == 1U && (cba2r & 1U) != 0U && (sctlr & 1U) == 0U) {
      printf ("HES_UFS: sid=0x60 reuse VA64 bypass slot=%u bank=%u\n", slot, cur_bank);
      return NULL;
    }
    if (s2cr_cur != 0U) {
      return "smmu-sid60-conflict";
    }
    printf ("HES_UFS: sid=0x60 currently on bank 0 (s2cr=0); redirecting to free bypass bank\n");
  } else if (matches > 1U) {
    return "smmu-multi";
  } else {
    if (free_slot == 0xFFFFFFFFU) {
      return "smmu-noslot";
    }
    slot = free_slot;
    printf ("HES_UFS: sid=0x60 unmatched; claiming free slot=%u\n", slot);
  }

  /* Collect all banks owned by other streams (USB SID 0x40 stays untouched!) */
  memset (used, 0, sizeof (used));
  for (i = 0; i < streams; i++) {
    if (i == slot) {
      continue;
    }
    uint32_t v = mmio_rd (smmu, SMMU_SMR (i));
    if ((v & 0x80000000U) == 0U) {
      continue;
    }
    uint32_t c = mmio_rd (smmu, SMMU_S2CR (i));
    if (((c >> 16) & 3U) == 0U && (c & 0xFFU) < banks) {
      used[c & 0xFFU] = 1U;
    }
  }

  for (i = 1U; i < banks; i++) {
    uint32_t cand = banks - i;
    if (used[cand] != 0U || cand < stage2) {
      continue;
    }
    if ((mmio_rd (smmu, SMMU_SCTLR (pages, cand)) & 1U) != 0U) {
      continue;
    }
    bank = cand;
    break;
  }
  if (bank == 0xFFFFFFFFU) {
    return "smmu-nobank";
  }

  mmio_wr (smmu, SMMU_SCTLR (pages, bank), 0U);
  mmio_wr (smmu, SMMU_CBA2R (bank), 1U);
  mmio_wr (smmu, SMMU_CBAR (bank), SMMU_BYPASS_CBAR);
  mmio_wr (smmu, SMMU_S2CR (slot), bank);
  if (matches == 0U) {
    mmio_wr (smmu, SMMU_SMR (slot), 0x80000000U | HES_UFS_SID);
  }
  __asm__ volatile ("dsb sy" ::: "memory");

  if (mmio_rd (smmu, SMMU_SMR (slot)) != (0x80000000U | HES_UFS_SID) ||
      (mmio_rd (smmu, SMMU_S2CR (slot)) & 0x300FFU) != bank ||
      ((mmio_rd (smmu, SMMU_CBAR (bank)) >> 16) & 3U) != 1U ||
      (mmio_rd (smmu, SMMU_CBA2R (bank)) & 1U) == 0U ||
      (mmio_rd (smmu, SMMU_SCTLR (pages, bank)) & 1U) != 0U) {
    return "smmu-readback";
  }
  printf ("HES_UFS: sid=0x60 bound VA64 bypass slot=%u bank=%u\n", slot, bank);
  return NULL;
}

static bool
ufs_uic_cmd (uintptr_t hc, uint32_t cmd, uint32_t arg1, uint32_t *out_arg3)
{
  if (!wait_reg_mask (hc, UFS_REG_HCS, 8U, 8U, 100U)) {
    return false;
  }
  uint32_t done_mask = (cmd == 0x18U) ? 0x420U : 0x400U;
  mmio_wr (hc, UFS_REG_IS, done_mask);
  mmio_wr (hc, UFS_REG_UICCMDARG1, arg1);
  mmio_wr (hc, UFS_REG_UICCMDARG2, 0U);
  mmio_wr (hc, UFS_REG_UICCMDARG3, 0U);
  mmio_wr (hc, UFS_REG_UICCMD, cmd);
  if (!wait_reg_mask (hc, UFS_REG_IS, 0x400U, 0x400U, 200U)) {
    return false;
  }
  uint32_t res = mmio_rd (hc, UFS_REG_UICCMDARG2) & 0xFFU;
  if (cmd == 0x18U && res == 0U) {
    if (!wait_reg_mask (hc, UFS_REG_IS, 0x20U, 0x20U, 500U)) {
      return false;
    }
  }
  if (out_arg3 != NULL) {
    *out_arg3 = mmio_rd (hc, UFS_REG_UICCMDARG3);
  }
  mmio_wr (hc, UFS_REG_IS, done_mask);
  return res == 0U && (mmio_rd (hc, UFS_REG_IS) & (UFS_FATAL_IS | 4U)) == 0U;
}

/* Issue a read-only UFS QUERY REQUEST (READ ATTRIBUTE, opcode 0x03) on slot 0. */
static int
ufs_query_read_attr (uintptr_t hc, uint64_t dma_pa, uint8_t idn,
                     uint32_t *out_val, uint8_t *out_resp, uint32_t *out_ocs)
{
  uint8_t *utrd = ufs_dma;
  uint8_t *ucd = ufs_dma + UFS_UCD_OFF;
  uint8_t *rsp = ucd + UFS_RSP_OFF;
  uint64_t ucd_pa = dma_pa + UFS_UCD_OFF;

  if (out_val != NULL) {
    *out_val = 0U;
  }
  if (out_resp != NULL) {
    *out_resp = 0xFFU;
  }
  if (out_ocs != NULL) {
    *out_ocs = 0xFFU;
  }
  if ((mmio_rd (hc, UFS_REG_UTRLDBR) & 1U) != 0U) {
    return -3;
  }

  memset (utrd, 0, 32U);
  memset (ucd, 0, 2048U);

  volatile uint32_t *uw = (volatile uint32_t *)utrd;
  uw[0] = 0x10000000U;
  uw[2] = 0x0FU;
  uw[4] = (uint32_t)ucd_pa;
  uw[5] = (uint32_t)(ucd_pa >> 32);
  uw[6] = (512U >> 2) | ((UFS_RSP_OFF >> 2) << 16);
  uw[7] = (UFS_PRDT_OFF >> 2) << 16;

  ucd[0] = 0x16U; /* QUERY REQUEST */
  ucd[3] = ufs_tag++;
  if (ufs_tag == 0U) {
    ufs_tag = 1U;
  }
  ucd[5] = 0x01U; /* Standard Read Request */
  ucd[12] = 0x03U; /* READ ATTRIBUTE */
  ucd[13] = idn;

  cache_civac (utrd, 32U);
  cache_civac (ucd, UFS_PRDT_OFF + 16U);
  mmio_wr (hc, UFS_REG_IS, 0xFFFFFFFFU);
  mmio_wr (hc, UFS_REG_UTRLDBR, 1U);

  if (!wait_reg_mask (hc, UFS_REG_UTRLDBR, 1U, 0U, 2000U)) {
    return -4;
  }
  cache_civac (utrd, 32U);
  cache_civac (rsp, 512U);

  uint32_t ocs = uw[2] & 0xFFU;
  if (out_ocs != NULL) {
    *out_ocs = ocs;
  }
  if (out_resp != NULL) {
    *out_resp = rsp[6];
  }
  if (out_val != NULL) {
    *out_val = be32 (rsp + 20U);
  }
  if (ocs != 0U) {
    return -5;
  }
  if ((rsp[0] & 0x3FU) != 0x36U || rsp[6] != 0U) {
    return -6;
  }
  return 0;
}

/* Issue one strictly read-only SCSI command (slot 0); WLUN 0xD0 allows only power wake SSU. */
static int
ufs_ro_scsi (uintptr_t hc, uint64_t dma_pa, uint8_t lun, const uint8_t cdb[16],
             uint32_t data_bytes, uint8_t *out_resp, uint8_t *out_scsi_status,
             uint32_t *out_ocs, uint32_t *out_sense)
{
  uint8_t *utrd = ufs_dma;
  uint8_t *ucd = ufs_dma + UFS_UCD_OFF;
  uint8_t *rsp = ucd + UFS_RSP_OFF;
  uint8_t *prdt = ucd + UFS_PRDT_OFF;
  uint8_t *data = ufs_dma + UFS_DATA_OFF;
  uint32_t dir = data_bytes ? UFS_DIR_FROM_DEVICE : UFS_DIR_NONE;
  uint64_t ucd_pa = dma_pa + UFS_UCD_OFF;
  uint64_t data_pa = dma_pa + UFS_DATA_OFF;
  uint8_t op = cdb[0];

  /* Hard runtime guard: no user writes; WLUN 0xD0 allows only ACTIVE wake SSU. */
  if (lun == 0xD0U) {
    if (op != 0x1BU || cdb[1] != 0U || cdb[2] != 0U || cdb[3] != 0U ||
        cdb[4] != 0x10U || cdb[5] != 0U || data_bytes != 0U) {
      return -1;
    }
  } else if (lun == 0x00U) {
    if (op != 0x00U && op != 0x12U && op != 0x25U && op != 0x28U) {
      return -1;
    }
  } else {
    return -1;
  }
  if (data_bytes > (UFS_DMA_BYTES - UFS_DATA_OFF) || (data_bytes & 3U) != 0U) {
    return -2;
  }
  if ((mmio_rd (hc, UFS_REG_UTRLDBR) & 1U) != 0U) {
    return -3;
  }

  memset (utrd, 0, 32U);
  memset (ucd, 0, 2048U);
  if (data_bytes > 0U) {
    memset (data, 0, data_bytes);
  }

  volatile uint32_t *uw = (volatile uint32_t *)utrd;
  uw[0] = 0x10000000U | (dir << 25);
  uw[2] = 0x0FU;
  uw[4] = (uint32_t)ucd_pa;
  uw[5] = (uint32_t)(ucd_pa >> 32);
  uw[6] = (512U >> 2) | ((UFS_RSP_OFF >> 2) << 16);
  uw[7] = (data_bytes ? 1U : 0U) | ((UFS_PRDT_OFF >> 2) << 16);

  ucd[0] = 0x01U; /* COMMAND UPIU */
  ucd[1] = data_bytes ? 0x40U : 0x00U; /* bit 6 = Read from device */
  ucd[2] = lun;
  ucd[3] = ufs_tag++;
  if (ufs_tag == 0U) {
    ufs_tag = 1U;
  }
  ucd[12] = (uint8_t)(data_bytes >> 24);
  ucd[13] = (uint8_t)(data_bytes >> 16);
  ucd[14] = (uint8_t)(data_bytes >> 8);
  ucd[15] = (uint8_t)data_bytes;
  memcpy (ucd + 16U, cdb, 16U);

  if (data_bytes > 0U) {
    uint32_t *pw = (uint32_t *)prdt;
    pw[0] = (uint32_t)data_pa;
    pw[1] = (uint32_t)(data_pa >> 32);
    pw[2] = 0U;
    pw[3] = data_bytes - 1U;
  }

  cache_civac (utrd, 32U);
  cache_civac (ucd, UFS_PRDT_OFF + 16U);
  if (data_bytes > 0U) {
    cache_civac (data, data_bytes);
  }
  mmio_wr (hc, UFS_REG_IS, 0xFFFFFFFFU);
  mmio_wr (hc, UFS_REG_UTRLDBR, 1U);

  if (!wait_reg_mask (hc, UFS_REG_UTRLDBR, 1U, 0U, 2000U)) {
    return -4;
  }
  cache_civac (utrd, 32U);
  cache_civac (rsp, 512U);
  if (data_bytes > 0U) {
    cache_civac (data, data_bytes);
  }

  uint32_t ocs = uw[2] & 0xFFU;
  if (out_ocs != NULL) {
    *out_ocs = ocs;
  }
  if (out_resp != NULL) {
    *out_resp = rsp[6];
  }
  if (out_scsi_status != NULL) {
    *out_scsi_status = rsp[7];
  }
  if (out_sense != NULL) {
    *out_sense = ((uint32_t)(rsp[36] & 0xFU) << 16) |
                 ((uint32_t)rsp[46] << 8) |
                 (uint32_t)rsp[47];
  }
  if (ocs != 0U) {
    return -5;
  }
  if ((rsp[0] & 0x3FU) != 0x21U || rsp[6] != 0U) {
    return -6;
  }
  if (rsp[7] != 0U) {
    return -7;
  }
  return 0;
}

static void
copy_ascii_trim (char *dst, size_t dst_cap, const uint8_t *src, size_t len)
{
  size_t n = 0;
  for (size_t i = 0; i < len && n + 1U < dst_cap; i++) {
    uint8_t c = src[i];
    dst[n++] = (c >= 32U && c <= 126U) ? (char)c : ' ';
  }
  while (n > 0U && dst[n - 1U] == ' ') {
    n--;
  }
  dst[n] = 0;
}

void
hes_ufs_ro_probe (void)
{
  uint32_t on = 0U;
  if (!PE_parse_boot_argn ("hes-ufs-probe", &on, sizeof (on)) || on != 1U) {
    return;
  }
  if (__atomic_exchange_n (&ufs_probed, 1U, __ATOMIC_ACQ_REL) != 0U) {
    return;
  }

  __asm__ volatile ("mrs %0, cntfrq_el0" : "=r" (ufs_freq));
  if (ufs_freq == 0U) {
    printf ("HES_UFS: cntfrq_el0=0, abort\n");
    return;
  }

  printf ("HES_UFS: === Stage 3B.1 read-only UFS probe begin ===\n");

  /* Step A: Read-only GCC and UFSHCI inspection */
  uintptr_t gcc = ml_io_map (HES_UFS_GCC_PAGE_PA, HES_UFS_GCC_PAGE_SIZE);
  uintptr_t hc = ml_io_map (HES_UFS_HC_PA, HES_UFS_HC_SIZE);
  if (gcc == 0U || hc == 0U) {
    printf ("HES_UFS: map failed gcc=%p hc=%p\n", (void *)gcc, (void *)hc);
    return;
  }

  uint32_t gdscr = mmio_rd (gcc, GCC_OFF_GDSCR);
  uint32_t axi = mmio_rd (gcc, GCC_OFF_AXI);
  uint32_t ahb = mmio_rd (gcc, GCC_OFF_AHB);
  uint32_t unipro = mmio_rd (gcc, GCC_OFF_UNIPRO);
  uint32_t ice = mmio_rd (gcc, GCC_OFF_ICE);
  uint32_t aux = mmio_rd (gcc, GCC_OFF_PHY_AUX);
  uint32_t aggre = mmio_rd (gcc, GCC_OFF_AGGRE);
  printf ("HES_UFS: gcc gdscr=0x%08x axi=0x%08x ahb=0x%08x unipro=0x%08x ice=0x%08x aux=0x%08x aggre=0x%08x\n",
          gdscr, axi, ahb, unipro, ice, aux, aggre);

  if ((gdscr & 0x80000000U) == 0U || !branch_on (axi) || !branch_on (ahb) || !branch_on (aggre)) {
    printf ("HES_UFS: bus clocks off, abort (read-only)\n");
    return;
  }

  uint32_t cap = mmio_rd (hc, UFS_REG_CAP);
  uint32_t ver = mmio_rd (hc, UFS_REG_VER);
  uint32_t ahit = mmio_rd (hc, UFS_REG_AHIT);
  uint32_t is = mmio_rd (hc, UFS_REG_IS);
  uint32_t ie = mmio_rd (hc, UFS_REG_IE);
  uint32_t hcs = mmio_rd (hc, UFS_REG_HCS);
  uint32_t hce = mmio_rd (hc, UFS_REG_HCE);
  uint32_t ba = mmio_rd (hc, UFS_REG_UTRLBA);
  uint32_t bau = mmio_rd (hc, UFS_REG_UTRLBAU);
  uint32_t dbr = mmio_rd (hc, UFS_REG_UTRLDBR);
  uint32_t rsr = mmio_rd (hc, UFS_REG_UTRLRSR);
  uint32_t mrdbr = mmio_rd (hc, UFS_REG_UTMRLDBR);
  uint32_t mcq = (cap & 0x40000000U) ? mmio_rd (hc, UFS_REG_MCQCFG) : 0U;
  printf ("HES_UFS: hc cap=0x%08x ver=0x%08x ahit=0x%08x is=0x%08x ie=0x%08x hcs=0x%08x hce=0x%08x\n",
          cap, ver, ahit, is, ie, hcs, hce);
  printf ("HES_UFS: hc utrlba=0x%08x%08x dbr=0x%08x rsr=0x%08x mrdbr=0x%08x mcq=0x%08x\n",
          bau, ba, dbr, rsr, mrdbr, mcq);

  if ((hce & 1U) == 0U || (hcs & 0x0FU) != 0x0FU) {
    printf ("HES_UFS: controller not ready (hce/hcs), abort\n");
    return;
  }
  if ((cap & 0x40000000U) != 0U && (mcq & 1U) != 0U) {
    printf ("HES_UFS: MCQ active, refusing legacy UTRL probe\n");
    return;
  }
  if (dbr != 0U || mrdbr != 0U) {
    printf ("HES_UFS: firmware request outstanding, abort\n");
    return;
  }
  if ((is & UFS_FATAL_IS) != 0U) {
    printf ("HES_UFS: fatal IS status set, abort\n");
    return;
  }

  /* Verify contiguous DMA physical address */
  uint64_t dma_pa = (uint64_t)ml_static_vtop ((vm_offset_t)ufs_dma);
  if (dma_pa == 0U || (dma_pa & 4095U) != 0U ||
      (uint64_t)ml_static_vtop ((vm_offset_t)(ufs_dma + UFS_DMA_BYTES - 1U)) != dma_pa + UFS_DMA_BYTES - 1U) {
    printf ("HES_UFS: DMA buffer not contiguous (pa=0x%llx), abort\n", (unsigned long long)dma_pa);
    return;
  }

  /* Stop UTRL before changing SID 0x60 SMMU routing */
  mmio_wr (hc, UFS_REG_IE, 0U);
  mmio_wr (hc, UFS_REG_UTRLRSR, 0U);
  if (!wait_reg_mask (hc, UFS_REG_UTRLRSR, 1U, 0U, 100U)) {
    printf ("HES_UFS: UTRLRSR stop timeout, abort\n");
    return;
  }

  /* Step B: SMMU SID 0x60 check and safe bypass claim */
  uintptr_t smmu = ml_io_map (HES_UFS_SMMU_PA, HES_UFS_SMMU_SIZE);
  if (smmu == 0U) {
    printf ("HES_UFS: smmu map failed\n");
    return;
  }
  const char *smmu_err = ufs_smmu_prepare (smmu, dma_pa, UFS_DMA_BYTES);
  if (smmu_err != NULL) {
    printf ("HES_UFS: smmu refused: %s\n", smmu_err);
    return;
  }

  /* Step C: Wake link if in Hibern8, start single-slot polled UTRL */
  if (ahit != 0U) {
    mmio_wr (hc, UFS_REG_AHIT, 0U);
  }
  uint32_t tx_state = 0xFFFFFFFFU;
  if (!ufs_uic_cmd (hc, 0x01U, 0x00410000U, &tx_state)) {
    printf ("HES_UFS: DME_GET TX_FSM_STATE failed\n");
    return;
  }
  printf ("HES_UFS: link tx_fsm_before=0x%x\n", tx_state);
  if (tx_state == 1U) {
    if (!ufs_uic_cmd (hc, 0x18U, 0U, NULL) || !ufs_uic_cmd (hc, 0x01U, 0x00410000U, &tx_state)) {
      printf ("HES_UFS: Hibern8 exit failed\n");
      return;
    }
    printf ("HES_UFS: link tx_fsm_after=0x%x\n", tx_state);
  }

  mmio_wr (hc, UFS_REG_IACR, 0U);
  mmio_wr (hc, UFS_REG_UTRLBA, (uint32_t)dma_pa);
  mmio_wr (hc, UFS_REG_UTRLBAU, (uint32_t)(dma_pa >> 32));
  mmio_wr (hc, UFS_REG_IS, mmio_rd (hc, UFS_REG_IS));
  mmio_wr (hc, UFS_REG_UTRLRSR, 1U);
  if (!wait_reg_mask (hc, UFS_REG_UTRLRSR, 1U, 1U, 100U) ||
      !wait_reg_mask (hc, UFS_REG_HCS, 3U, 3U, 100U)) {
    printf ("HES_UFS: UTRLRSR start timeout\n");
    goto stop_utrl;
  }

  uint8_t *data = ufs_dma + UFS_DATA_OFF;
  uint8_t resp = 0xFFU;
  uint8_t scsi_st = 0xFFU;
  uint32_t ocs = 0xFFU;
  uint32_t sense = 0U;
  int rc;

  /* 0. Query bCurrentPowerMode (0x02) and wake UFS Device WLUN 0xD0 from UFS-PowerDown */
  uint32_t pwr_before = 0U, pwr_after = 0U, q_ocs = 0xFFU;
  uint8_t q_resp = 0xFFU;
  (void)ufs_query_read_attr (hc, dma_pa, 0x02U, &pwr_before, &q_resp, &q_ocs);
  uint8_t cdb_ssu[16] = { 0x1BU, 0U, 0U, 0U, 0x10U, 0U };
  rc = ufs_ro_scsi (hc, dma_pa, 0xD0U, cdb_ssu, 0U, &resp, &scsi_st, &ocs, &sense);
  ufs_delay_ms (50U);
  uint32_t q2_ocs = 0xFFU;
  uint8_t q2_resp = 0xFFU;
  (void)ufs_query_read_attr (hc, dma_pa, 0x02U, &pwr_after, &q2_resp, &q2_ocs);
  printf ("HES_UFS: power before=0x%02x (qocs=0x%x qresp=0x%02x) ssu rc=%d ocs=0x%x resp=0x%02x scsi=0x%02x sense=0x%06x after=0x%02x\n",
          pwr_before, q_ocs, q_resp, rc, ocs, resp, scsi_st, sense, pwr_after);

  /* 1. TEST UNIT READY (up to 3 tries for initial Unit Attention) */
  uint8_t cdb_tur[16] = { 0x00U };
  for (unsigned t = 0; t < 3U; t++) {
    rc = ufs_ro_scsi (hc, dma_pa, 0x00U, cdb_tur, 0U, &resp, &scsi_st, &ocs, &sense);
    printf ("HES_UFS: TUR[%u] rc=%d ocs=0x%x resp=0x%02x scsi=0x%02x sense=0x%06x\n",
            t, rc, ocs, resp, scsi_st, sense);
    if (rc == 0 && scsi_st == 0U) {
      break;
    }
  }

  /* 2. INQUIRY (36 bytes) */
  uint8_t cdb_inq[16] = { 0x12U, 0U, 0U, 0U, 36U, 0U };
  rc = ufs_ro_scsi (hc, dma_pa, 0x00U, cdb_inq, 36U, &resp, &scsi_st, &ocs, &sense);
  if (rc == 0 && scsi_st == 0U) {
    char vendor[12], prod[20], rev[8];
    copy_ascii_trim (vendor, sizeof (vendor), data + 8U, 8U);
    copy_ascii_trim (prod, sizeof (prod), data + 16U, 16U);
    copy_ascii_trim (rev, sizeof (rev), data + 32U, 4U);
    printf ("HES_UFS: INQUIRY vendor='%s' product='%s' rev='%s'\n", vendor, prod, rev);
  } else {
    printf ("HES_UFS: INQUIRY failed rc=%d ocs=0x%x resp=0x%02x scsi=0x%02x sense=0x%06x\n",
            rc, ocs, resp, scsi_st, sense);
    goto stop_utrl;
  }

  /* 3. READ CAPACITY(10) (8 bytes) */
  uint8_t cdb_cap[16] = { 0x25U };
  rc = ufs_ro_scsi (hc, dma_pa, 0x00U, cdb_cap, 8U, &resp, &scsi_st, &ocs, &sense);
  if (rc != 0 || scsi_st != 0U) {
    printf ("HES_UFS: READ_CAPACITY10 failed rc=%d ocs=0x%x resp=0x%02x scsi=0x%02x sense=0x%06x\n",
            rc, ocs, resp, scsi_st, sense);
    goto stop_utrl;
  }
  uint32_t last_lba = be32 (data);
  uint32_t blksz = be32 (data + 4U);
  uint64_t blocks = (uint64_t)last_lba + 1ULL;
  printf ("HES_UFS: LUN0 blocks=%llu last_lba=%u blksz=%u\n",
          (unsigned long long)blocks, last_lba, blksz);
  if (blksz != UFS_SECTOR_BYTES) {
    printf ("HES_UFS: unexpected blksz %u != 4096\n", blksz);
    goto stop_utrl;
  }

  /* 4. READ(10) GPT Header at LBA 1 (1 sector = 4096 B) */
  uint8_t cdb_gpt[16] = { 0x28U, 0U, 0U, 0U, 0U, 1U, 0U, 0U, 1U, 0U };
  rc = ufs_ro_scsi (hc, dma_pa, 0x00U, cdb_gpt, UFS_SECTOR_BYTES, &resp, &scsi_st, &ocs, &sense);
  if (rc != 0 || scsi_st != 0U) {
    printf ("HES_UFS: READ GPT hdr failed rc=%d ocs=0x%x resp=0x%02x scsi=0x%02x sense=0x%06x\n",
            rc, ocs, resp, scsi_st, sense);
    goto stop_utrl;
  }
  if (memcmp (data, "EFI PART", 8U) != 0) {
    printf ("HES_UFS: GPT magic mismatch\n");
    goto stop_utrl;
  }
  uint32_t hdr_sz = le32 (data + 12U);
  uint32_t hdr_crc_stored = le32 (data + 16U);
  uint32_t hdr_crc_calc = (hdr_sz >= 92U && hdr_sz <= 4096U) ? gpt_crc32 (data, hdr_sz, true) : 0U;
  uint64_t my_lba = le64 (data + 24U);
  uint64_t alt_lba = le64 (data + 32U);
  uint64_t first_u = le64 (data + 40U);
  uint64_t last_u = le64 (data + 48U);
  uint64_t ent_lba = le64 (data + 72U);
  uint32_t num_ent = le32 (data + 80U);
  uint32_t ent_sz = le32 (data + 84U);
  uint32_t ent_crc_stored = le32 (data + 88U);
  printf ("HES_UFS: GPT hdr crc=%s (0x%08x) my=%llu alt=%llu usable=%llu..%llu ent_lba=%llu num=%u sz=%u\n",
          (hdr_crc_calc == hdr_crc_stored) ? "OK" : "FAIL", hdr_crc_stored,
          (unsigned long long)my_lba, (unsigned long long)alt_lba,
          (unsigned long long)first_u, (unsigned long long)last_u,
          (unsigned long long)ent_lba, num_ent, ent_sz);

  /* 5. READ(10) GPT Entries (up to 2 sectors = 8192 B for 64x128 entries) */
  uint32_t tbl_bytes = num_ent * ent_sz;
  uint32_t tbl_secs = (tbl_bytes + UFS_SECTOR_BYTES - 1U) / UFS_SECTOR_BYTES;
  if (ent_sz == 128U && num_ent > 0U && tbl_secs <= 2U && ent_lba < 64ULL) {
    uint8_t cdb_ent[16] = {
      0x28U, 0U,
      (uint8_t)(ent_lba >> 24), (uint8_t)(ent_lba >> 16),
      (uint8_t)(ent_lba >> 8), (uint8_t)ent_lba,
      0U, 0U, (uint8_t)tbl_secs, 0U
    };
    rc = ufs_ro_scsi (hc, dma_pa, 0x00U, cdb_ent, tbl_secs * UFS_SECTOR_BYTES, &resp, &scsi_st, &ocs, &sense);
    if (rc == 0 && scsi_st == 0U) {
      uint32_t ent_crc_calc = gpt_crc32 (data, tbl_bytes, false);
      uint32_t used = 0U;
      printf ("HES_UFS: GPT entries crc=%s (0x%08x)\n",
              (ent_crc_calc == ent_crc_stored) ? "OK" : "FAIL", ent_crc_stored);
      for (uint32_t i = 0; i < num_ent; i++) {
        const uint8_t *e = data + (size_t)i * ent_sz;
        bool nonzero = false;
        for (unsigned k = 0; k < 16U; k++) {
          if (e[k] != 0U) {
            nonzero = true;
            break;
          }
        }
        if (!nonzero) {
          continue;
        }
        used++;
        if (utf16_name_eq (e + 56U, "ssd") ||
            utf16_name_eq (e + 56U, "super") ||
            utf16_name_eq (e + 56U, "userdata") ||
            utf16_name_eq (e + 56U, "efisp") ||
            utf16_name_eq (e + 56U, "unixnu")) {
          char name[37];
          for (unsigned c = 0; c < 36U; c++) {
            uint8_t ch = e[56U + c * 2U];
            name[c] = (ch >= 32U && ch <= 126U) ? (char)ch : 0;
            if (name[c] == 0) {
              break;
            }
          }
          name[36] = 0;
          printf ("HES_UFS: part sda%u name=%s lba=%llu..%llu\n",
                  i + 1U, name,
                  (unsigned long long)le64 (e + 32U),
                  (unsigned long long)le64 (e + 40U));
        }
      }
      printf ("HES_UFS: GPT used=%u/%u\n", used, num_ent);
    } else {
      printf ("HES_UFS: READ GPT entries failed rc=%d ocs=0x%x resp=0x%02x scsi=0x%02x sense=0x%06x\n",
              rc, ocs, resp, scsi_st, sense);
    }
  } else {
    printf ("HES_UFS: skipping entries read (num=%u sz=%u secs=%u)\n", num_ent, ent_sz, tbl_secs);
  }

stop_utrl:
  mmio_wr (hc, UFS_REG_UTRLRSR, 0U);
  (void)wait_reg_mask (hc, UFS_REG_UTRLRSR, 1U, 0U, 100U);
  printf ("HES_UFS: === Stage 3B.1 read-only UFS probe done (UTRL stopped) ===\n");
}
