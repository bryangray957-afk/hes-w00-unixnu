/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesWcn7850Tables.h"
#include "HesWcn7850Hw.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { PAGE = 4096, MAX_PAGES = 20, CAP = MAX_PAGES * PAGE };
_Alignas(PAGE) static uint8_t raw[CAP + 2 * PAGE];
static uint8_t *const storage = raw + PAGE;
static const uint64_t pa_mask = (UINT64_C(1) << 40) - PAGE;

static uint64_t load(const uint8_t *p)
{
	uint64_t n = 0;
	for (unsigned i = 0; i < 8; ++i)
		n |= (uint64_t)p[i] << (8 * i);
	return n;
}

static void filled(const uint8_t *p, size_t n, uint8_t v)
{
	for (size_t i = 0; i < n; ++i)
		assert(p[i] == v);
}

/* Decode the architecture's three levels and reconstruct each virtual
 * address, without using the production builder's indexing helpers. */
static void audit(const struct hes_wcn_smmu_map *m)
{
	bool seen[MAX_PAGES] = {true};
	size_t leaves = 0, msi_leaves = 0, table_count = 1;
	for (unsigned a = 0; a < 512; ++a) {
		uint64_t root = load(storage + a * 8);
		if (!root)
			continue;
		assert(a < 64 && (root & ~pa_mask) == 3);
		uint64_t next = root & pa_mask;
		assert(next >= m->ttbr0 && next - m->ttbr0 < m->table_bytes);
		size_t l2 = (size_t)(next - m->ttbr0) / PAGE;
		assert(!seen[l2]); seen[l2] = true; ++table_count;
		for (unsigned b = 0; b < 512; ++b) {
			uint64_t entry = load(storage + l2 * PAGE + b * 8);
			if (!entry)
				continue;
			assert((entry & ~pa_mask) == 3);
			next = entry & pa_mask;
			assert(next >= m->ttbr0 && next - m->ttbr0 < m->table_bytes);
			size_t l3 = (size_t)(next - m->ttbr0) / PAGE;
			assert(!seen[l3]); seen[l3] = true; ++table_count;
			for (unsigned c = 0; c < 512; ++c) {
				uint64_t pte = load(storage + l3 * PAGE + c * 8);
				if (!pte)
					continue;
				uint64_t va = ((uint64_t)a << 30) | ((uint64_t)b << 21) | ((uint64_t)c << 12);
				if (m->msi_phys && va == UINT64_C(0x98000000)) {
					assert(m->msi_iova == va + 0x40 && m->msi_phys == UINT64_C(0x17050040));
					assert((pte & pa_mask) == UINT64_C(0x17050000));
					assert(((pte >> 2) & 7) == 1);
					++msi_leaves;
				} else {
					assert(va >= m->iova && va - m->iova < m->bytes);
					assert((pte & pa_mask) == m->phys + va - m->iova);
					assert(((pte >> 2) & 7) == 0);
					++leaves;
				}
				assert((pte & 3) == 3);
				assert(((pte >> 6) & 3) == 1 && ((pte >> 8) & 3) == 2);
				assert((pte & (UINT64_C(1) << 10)) && (pte & (UINT64_C(1) << 11)));
				assert(((pte >> 53) & 3) == 3);
				assert(!(pte & ~(pa_mask | UINT64_C(0x0060000000000e47))));
			}
		}
	}
	assert(leaves == m->bytes / PAGE && table_count == m->table_bytes / PAGE);
	assert(msi_leaves == (m->msi_phys ? 1U : 0U));
	for (size_t i = 0; i < table_count; ++i)
		assert(seen[i]);
	filled(raw, PAGE, 0xa5);
	filled(storage + m->table_bytes, sizeof(raw) - PAGE - m->table_bytes, 0xa5);
}

static void build(uint64_t iova, uint64_t phys, size_t bytes, bool top_tables, bool msi)
{
	memset(raw, 0xa5, sizeof(raw));
	size_t need = hes_wcn_smmu_table_bytes(iova, bytes, msi);
	assert(need && need <= CAP);
	uint64_t table = top_tables ? (UINT64_C(1) << 40) - need : UINT64_C(0x124000000);
	struct hes_wcn_smmu_map m;
	assert(hes_wcn_smmu_tables_build(storage, CAP, table, iova, phys, bytes, msi ? HES_WCN_MSI_TARGET : 0, &m));
	assert(m.ttbr0 == table && m.iova == iova && m.phys == phys && m.bytes == bytes && m.table_bytes == need);
	assert(m.msi_phys == (msi ? HES_WCN_MSI_TARGET : 0) && m.msi_iova == (msi ? HES_WCN_MSI_IOVA : 0));
	audit(&m);
}

static void reject_msi(size_t cap, uint64_t table, uint64_t iova, uint64_t phys, size_t bytes, uint64_t msi)
{
	struct hes_wcn_smmu_map m, before;
	memset(raw, 0xa5, sizeof(raw)); memset(&m, 0x5a, sizeof(m)); before = m;
	assert(!hes_wcn_smmu_tables_build(storage, cap, table, iova, phys, bytes, msi, &m));
	assert(!memcmp(&m, &before, sizeof(m))); filled(raw, sizeof(raw), 0xa5);
}
static void reject(size_t cap, uint64_t table, uint64_t iova, uint64_t phys, size_t bytes)
{
	reject_msi(cap, table, iova, phys, bytes, 0);
}

int main(void)
{
	const uint64_t base = HES_WCN_IOVA_BASE + PAGE, phys = UINT64_C(0x880000000), table = UINT64_C(0x124000000);
	const unsigned offsets[] = {1, 2, 255, 256, 511, 512, 513, 1023, 1024, 4095};
	const unsigned counts[] = {1, 2, 511, 512, 513, 8191, 8192};
	unsigned cases = 0;
	for (unsigned msi = 0; msi < 2; ++msi) {
	for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i)
		for (size_t j = 0; j < sizeof(counts) / sizeof(counts[0]); ++j) {
			build(HES_WCN_IOVA_BASE + offsets[i] * PAGE, phys, counts[j] * PAGE, (cases & 1) != 0, msi != 0);
			++cases;
		}
	build(HES_WCN_IPA_IOVA - PAGE, (UINT64_C(1) << 40) - PAGE, PAGE, false, msi != 0);
	build(HES_WCN_IPA_IOVA - HES_WCN_POOL_SIZE, phys, HES_WCN_POOL_SIZE, true, msi != 0);
	build(base, table + 3 * PAGE, PAGE, false, msi != 0);
	build(base, table - PAGE, PAGE, false, msi != 0);
	for (unsigned pages = 1; pages <= 8192; ++pages) {
		size_t n = hes_wcn_smmu_table_bytes(base, pages * PAGE, msi != 0);
		assert(n >= 3 * PAGE && n <= CAP && !(n & (PAGE - 1)));
		if (pages == 8192)
			assert(n == 19 * PAGE);
	}
	}
	/* The first data L3 can be shared with MSI, or separated by a large
	 * hole. Exercise exact capacity on both sides of that transition. */
	assert(hes_wcn_smmu_table_bytes(HES_WCN_IOVA_BASE + 511 * PAGE, PAGE, true) == 3 * PAGE);
	assert(hes_wcn_smmu_table_bytes(HES_WCN_IOVA_BASE + 512 * PAGE, PAGE, true) == 4 * PAGE);
	assert(hes_wcn_smmu_table_bytes(HES_WCN_IOVA_BASE + 513 * PAGE, HES_WCN_POOL_SIZE, true) == CAP);
	reject_msi(3 * PAGE, table, HES_WCN_IOVA_BASE + 512 * PAGE, phys, PAGE, HES_WCN_MSI_TARGET);
	reject_msi(CAP - 1, table, HES_WCN_IOVA_BASE + 513 * PAGE, phys, HES_WCN_POOL_SIZE, HES_WCN_MSI_TARGET);
	const uint64_t bad_targets[] = {HES_WCN_MSI_TARGET - 1, HES_WCN_MSI_TARGET + 1,
	    HES_WCN_MSI_TARGET + 4, HES_WCN_MSI_TARGET + PAGE, HES_WCN_ITS_BASE, UINT64_C(0x17050000),
	    UINT64_C(0x08000000), UINT64_C(1) << 40, UINT64_MAX};
	for (size_t i = 0; i < sizeof(bad_targets) / sizeof(bad_targets[0]); ++i)
		reject_msi(CAP, table, base, phys, PAGE, bad_targets[i]);
	reject_msi(CAP, UINT64_C(0x17050000), base, phys, PAGE, HES_WCN_MSI_TARGET);
	reject_msi(CAP, UINT64_C(0x17050000) - PAGE, base, phys, PAGE, HES_WCN_MSI_TARGET);
	reject_msi(CAP, table, base, UINT64_C(0x17050000), PAGE, HES_WCN_MSI_TARGET);
	reject_msi(CAP, table, base, UINT64_C(0x17050000) - PAGE, 2 * PAGE, HES_WCN_MSI_TARGET);
	reject(3 * PAGE - 1, table, base, phys, PAGE);
	reject(CAP, 0, base, phys, PAGE); reject(CAP, table + 1, base, phys, PAGE);
	reject(CAP, UINT64_C(1) << 40, base, phys, PAGE);
	reject(CAP, (UINT64_C(1) << 40) - PAGE, base, phys, PAGE);
	reject(CAP, table, base, 0, PAGE); reject(CAP, table, base, phys + 1, PAGE);
	reject(CAP, table, base, UINT64_C(1) << 40, PAGE);
	reject(CAP, table, base, (UINT64_C(1) << 40) - PAGE, 2 * PAGE);
	reject(CAP, table, base, table, PAGE); reject(CAP, table, base, table + PAGE, PAGE);
	reject(CAP, table, base, table - PAGE, 2 * PAGE);
	reject(CAP, table, HES_WCN_IOVA_BASE, phys, PAGE);
	reject(CAP, table, base + 1, phys, PAGE); reject(CAP, table, base, phys, 0);
	reject(CAP, table, base, phys, 1); reject(CAP, table, base, phys, HES_WCN_POOL_SIZE + PAGE);
	reject(CAP, table, HES_WCN_IPA_IOVA, phys, PAGE);
	reject(CAP, table, HES_WCN_IPA_IOVA - PAGE, phys, 2 * PAGE);
	reject(CAP, table, UINT64_MAX & ~UINT64_C(4095), phys, PAGE);
	reject(CAP, table, base, phys, SIZE_MAX);
	struct hes_wcn_smmu_map m;
	assert(!hes_wcn_smmu_tables_build(NULL, CAP, table, base, phys, PAGE, 0, &m));
	assert(!hes_wcn_smmu_tables_build(storage + 1, CAP, table, base, phys, PAGE, 0, &m));
	assert(!hes_wcn_smmu_tables_build(storage, CAP, table, base, phys, PAGE, 0, NULL));
	assert(!hes_wcn_smmu_tables_build(storage, CAP, table, base, phys, PAGE, 0, (struct hes_wcn_smmu_map *)storage));
	assert(!hes_wcn_smmu_tables_build((uint8_t *)(UINTPTR_MAX & ~(uintptr_t)4095), CAP, table, base, phys, PAGE, 0, &m));
	filled(raw, sizeof(raw), 0xa5);
	printf("WCN SMMU tables: %u complete independent tree walks, 16384 size plans, sparse MSI/Device attributes and invalid/overlap/40-bit boundaries passed\n", cases + 8);
	return 0;
}
