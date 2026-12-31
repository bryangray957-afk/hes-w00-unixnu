/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_WCN7850_TABLES_H
#define HES_WCN7850_TABLES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Private, immutable 4K-granule Stage-1 tables for the pinned arena only.
 * Both CPU table storage and SMMU walks use Outer Shareable Normal NC.
 * No live edits, block mappings, MSI mappings or page-table self-mapping. */
#define HES_WCN_SMMU_PAGE 4096U
struct hes_wcn_smmu_map {
	uint64_t ttbr0, iova, phys;
	size_t bytes, table_bytes;
};

size_t hes_wcn_smmu_table_bytes(uint64_t iova, size_t bytes);
/* Physical ranges must be disjoint, contiguous and below 40 bits. Storage
 * must be 4K-aligned and pinned until teardown is confirmed. On rejection
 * neither storage nor out is modified. This function performs no MMIO;
 * publish the completed tables with a system barrier before enabling walks. */
bool hes_wcn_smmu_tables_build(uint8_t *storage, size_t cap, uint64_t table_phys,
                                 uint64_t iova, uint64_t phys, size_t bytes,
                                 struct hes_wcn_smmu_map *out);

#ifdef __cplusplus
}
#endif
#endif
