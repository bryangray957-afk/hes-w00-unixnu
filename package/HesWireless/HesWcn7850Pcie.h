/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_WCN7850_PCIE_H
#define HES_WCN7850_PCIE_H

#include <stdbool.h>
#include <stdint.h>

#include "HesWcn7850Hw.h"
#include "HesWcn7850Proto.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Aligned 32-bit accesses, by physical address. A missing write callback
 * restricts CFG0 to an already enabled window. */
struct hes_wcn_pcie_io {
	void *ctx;
	bool (*read)(void *, uint64_t, uint32_t *);
	bool (*write)(void *, uint64_t, uint32_t);
};

#define HES_WCN_CFG0_BASE (HES_WCN_DM_CORE_BASE + 0x100000U)
#define HES_WCN_GCC_PCIE  (HES_WCN_GCC_BASE + 0x6b000U)
#define HES_WCN_GCC_QTB   (HES_WCN_GCC_BASE + 0x1007cU)

struct hes_wcn_pcie_clocks {
	uint32_t core_domain, phy_domain;
	bool parf, phy, link;
};

struct hes_wcn_parf {
	uint32_t sys_ctrl, phy_ctrl, ltssm;
};

struct hes_wcn_phy {
	uint32_t status, power_down;
	bool locked, powered;
};

struct hes_wcn_endpoint {
	uint32_t id, class_rev, command, bar0, bar1;
};

struct hes_wcn_mhi_bhi {
	uint32_t mhi_status, bhi_offset, exec_env, image_id, status, error_code;
	enum hes_wcn_mhi_state state;
};

/* Census functions never write. Read the GCC gates before PARF or PHY. */
bool hes_wcn_pcie_census_clocks(const struct hes_wcn_pcie_io *io,
                                struct hes_wcn_pcie_clocks *out);
bool hes_wcn_pcie_census_parf(const struct hes_wcn_pcie_io *io, struct hes_wcn_parf *out);
bool hes_wcn_pcie_census_phy(const struct hes_wcn_pcie_io *io, struct hes_wcn_phy *out);
bool hes_wcn_pcie_link_up(const struct hes_wcn_pcie_io *io);

/* Only borrow the enable bit of a matching, dormant outbound CFG0 window
 * with exclusive ownership. Never size a BAR or change PCI config space. */
bool hes_wcn_pcie_cfg0(const struct hes_wcn_pcie_io *io, struct hes_wcn_endpoint *out);
bool hes_wcn_pcie_bar0_ready(const struct hes_wcn_pcie_io *io,
                             const struct hes_wcn_endpoint *ep);

/* Caller has verified BAR0 forwarding. The accessible span can be smaller
 * than the BAR. image_id is the BHI image transfer sequence (session ID). */
bool hes_wcn_mhi_bhi_read_state(const struct hes_wcn_pcie_io *io, uint32_t span,
                                 struct hes_wcn_mhi_bhi *out);

/* Mode 3 only. The platform must quiesce both streams and exclusively
 * reserve their existing, disabled context and ASID. The 4K-granule
 * 36-bit VA table must be immutable, Normal NC and pinned, mapping only the
 * WCN-owned arena and exclusive ITS owner's single MSI page. Publish its
 * stores before enabling the context.
 * Every arena leaf uses AttrIndx 0 (Normal NC) and SH=2 (Outer Shareable),
 * matching Stage's CPU map; no WB data leaves or cached CPU aliases.
 * The MSI leaf uses AttrIndx 1 (Device-nGnRE, MAIR0 Attr1=0x04) and is XN.
 * Table walks use Normal NC/Outer Shareable for the separate table pool. */
struct hes_wcn_stage1 {
	uint64_t ttbr0;
	uint32_t bank, asid;
};
bool hes_wcn_smmu_stage1(const struct hes_wcn_pcie_io *io, const struct hes_wcn_stage1 *s);

#ifdef __cplusplus
}
#endif
#endif
