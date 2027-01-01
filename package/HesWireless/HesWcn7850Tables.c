/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesWcn7850Tables.h"
#include "HesWcn7850Hw.h"
#include "HesWcn7850Wire.h"

#include <string.h>

/* 36-bit input, 40-bit output, starting at L1. The board's entire data
 * aperture is within one 1GB L1 slot. Each L3 table covers 2MB. An optional
 * MSI page can share the first data L3 or need one separate sparse L3. */
size_t
hes_wcn_smmu_table_bytes(uint64_t iova, size_t bytes, bool with_msi)
{
	if (!bytes || bytes > HES_WCN_POOL_SIZE || ((iova | bytes) & 4095U) ||
	    iova < HES_WCN_IOVA_BASE + HES_WCN_MSI_SIZE || iova >= HES_WCN_IPA_IOVA ||
	    bytes > HES_WCN_IPA_IOVA - iova)
		return 0;
	uint64_t last = iova + bytes - 1;
	if ((iova >> 30) != (last >> 30) || (last >> 36))
		return 0;
	const bool separate_msi = with_msi && (iova >> 21) != (HES_WCN_IOVA_BASE >> 21);
	return (size_t)(3 + (last >> 21) - (iova >> 21) + separate_msi) * HES_WCN_SMMU_PAGE;
}

static bool
physical_span(uint64_t pa, size_t bytes)
{
	const uint64_t limit = UINT64_C(1) << 40;
	return pa && !(pa & 4095U) && pa < limit && bytes <= limit - pa;
}

static bool
overlap(uint64_t a, size_t n, uint64_t b, size_t m)
{
	return a <= b ? b - a < n : a - b < m;
}

bool
hes_wcn_smmu_tables_build(uint8_t *storage, size_t cap, uint64_t table_phys,
                           uint64_t iova, uint64_t phys, size_t bytes, uint64_t msi_target,
                           struct hes_wcn_smmu_map *out)
{
	const bool with_msi = msi_target != 0;
	const uint64_t msi_page = msi_target & ~UINT64_C(4095);
	size_t need = hes_wcn_smmu_table_bytes(iova, bytes, with_msi);
	uintptr_t start = (uintptr_t)storage;
	if (!need || !storage || !out || (start & 4095U) || cap < need ||
	    start > UINTPTR_MAX - need ||
	    overlap(start, need, (uintptr_t)out, sizeof(*out)) ||
	    !physical_span(table_phys, need) || !physical_span(phys, bytes) ||
	    overlap(table_phys, need, phys, bytes) ||
	    (with_msi && (msi_target != HES_WCN_MSI_TARGET ||
	        overlap(table_phys, need, msi_page, HES_WCN_MSI_SIZE) ||
	        overlap(phys, bytes, msi_page, HES_WCN_MSI_SIZE))))
		return false;

	/* Descriptor ABI: table/page=3; AttrIndx=0; AP=01 (RW including
	 * unprivileged DMA); SH=10; AF=1; nG=1; UXN/PXN=1. The MAIR0 Attr0
	 * value is 0x44. Default non-secure S1 format, without an NS quirk. */
	const uint64_t leaf = UINT64_C(3) | (UINT64_C(1) << 6) |
	    (UINT64_C(2) << 8) | (UINT64_C(1) << 10) | (UINT64_C(1) << 11) |
	    (UINT64_C(3) << 53);
	const uint64_t first = iova >> 21;
	const size_t extra = with_msi && first != (HES_WCN_IOVA_BASE >> 21);
	memset(storage, 0, need);
	put64(storage + (size_t)(iova >> 30) * 8, (table_phys + 4096U) | 3U);
	if (with_msi) {
		put64(storage + 4096U + (size_t)((HES_WCN_IOVA_BASE >> 21) & 511U) * 8,
		      (table_phys + 2 * 4096U) | 3U);
		put64(storage + 2 * 4096U + (size_t)((HES_WCN_IOVA_BASE >> 12) & 511U) * 8,
		      msi_page | leaf | (UINT64_C(1) << 2));
	}
	for (size_t j = 0; j < need / 4096U - 2 - extra; ++j)
		put64(storage + 4096U + (size_t)((first + j) & 511U) * 8,
		      (table_phys + (j + 2 + extra) * 4096U) | 3U);
	for (size_t j = 0; j < bytes / 4096U; ++j) {
		uint64_t va = iova + j * 4096U;
		size_t table = (size_t)((va >> 21) - first) + 2 + extra;
		put64(storage + table * 4096U + (size_t)((va >> 12) & 511U) * 8,
		      (phys + j * 4096U) | leaf);
	}
	*out = (struct hes_wcn_smmu_map){table_phys, iova, phys, bytes, need,
	    with_msi ? HES_WCN_MSI_IOVA : 0, msi_target};
	return true;
}
