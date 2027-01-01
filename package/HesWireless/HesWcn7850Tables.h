/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_WCN7850_TABLES_H
#define HES_WCN7850_TABLES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Private, immutable 4K-granule Stage-1 tables for the pinned arena and
 * optionally the exclusive ITS owner's one-page MSI doorbell.
 * Both CPU table storage and SMMU walks use Outer Shareable Normal NC.
 * No live edits, block mappings or page-table self-mapping. */
#define HES_WCN_SMMU_PAGE 4096U
struct hes_wcn_smmu_map {
	uint64_t ttbr0, iova, phys;
	size_t bytes, table_bytes;
	uint64_t msi_iova, msi_phys; /* exact doorbell addresses, or both zero */
};

size_t hes_wcn_smmu_table_bytes(uint64_t iova, size_t bytes, bool with_msi);
/* Physical ranges must be disjoint, contiguous and below 40 bits. Storage
 * must be 4K-aligned and pinned until teardown is confirmed. On rejection
 * neither storage nor out is modified. A zero msi_target builds data-only
 * tables. Otherwise the target must be supplied by the exclusive ITS owner
 * and equal this board's supported GITS_TRANSLATER address. Only its page
 * is mapped, at HES_WCN_IOVA_BASE with Device-nGnRE/execute-never attributes,
 * preserving the doorbell's 0x40 page offset in out.msi_iova;
 * the gap to the arena stays unmapped. S1 AP cannot express write-only, so
 * the doorbell leaf permits RW, with no CPU alias created here.
 * This builder does not establish ownership or enable interrupts.
 * This function performs no MMIO;
 * publish the completed tables with a system barrier before enabling walks. */
bool hes_wcn_smmu_tables_build(uint8_t *storage, size_t cap, uint64_t table_phys,
                                 uint64_t iova, uint64_t phys, size_t bytes, uint64_t msi_target,
                                 struct hes_wcn_smmu_map *out);

#ifdef __cplusplus
}
#endif
#endif
