/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesWcn7850Pcie.h"

#define BIT31 (UINT32_C(1) << 31)

static bool
read_reg(const struct hes_wcn_pcie_io *io, uint64_t pa, uint32_t *v)
{
	return io && io->read && io->read(io->ctx, pa, v) && *v != UINT32_MAX;
}

bool
hes_wcn_pcie_census_clocks(const struct hes_wcn_pcie_io *io,
                            struct hes_wcn_pcie_clocks *out)
{
	/* GCC PCIe0 and PHY GDSCR.PWR_ON, BCR.BLK_ARES and CBCR.CLK_OFF.
	 * A clock-controller binding index is not a byte offset. */
	const uint64_t gcc = HES_WCN_GCC_PCIE;
	struct hes_wcn_pcie_clocks c;
	uint32_t reset, phy_reset, ahb, aux, phy_aux, pipe, master, slave, q2a;
	if (!out || !read_reg(io, gcc + 0x004, &c.core_domain) ||
	    !read_reg(io, gcc + 0x1000, &c.phy_domain) ||
	    !read_reg(io, gcc, &reset) || !read_reg(io, gcc + 0x101c, &phy_reset) ||
	    !read_reg(io, gcc + 0x040, &ahb) || !read_reg(io, gcc + 0x044, &aux) ||
	    !read_reg(io, gcc + 0x054, &phy_aux) || !read_reg(io, gcc + 0x064, &pipe) ||
	    !read_reg(io, gcc + 0x030, &master) || !read_reg(io, gcc + 0x020, &slave) ||
	    !read_reg(io, gcc + 0x01c, &q2a))
		return false;

	c.parf = (c.core_domain & BIT31) && !(reset & 1U) && !((ahb | aux) & BIT31);
	c.phy = c.parf && (c.phy_domain & BIT31) && !(phy_reset & 1U) && !(phy_aux & BIT31);
	c.link = c.phy && !((pipe | master | slave | q2a) & BIT31);
	*out = c;
	return true;
}

bool
hes_wcn_pcie_census_parf(const struct hes_wcn_pcie_io *io, struct hes_wcn_parf *out)
{
	struct hes_wcn_parf p;
	if (!out || !read_reg(io, HES_WCN_PARF_BASE, &p.sys_ctrl) ||
	    !read_reg(io, HES_WCN_PARF_BASE + 0x40, &p.phy_ctrl) ||
	    !read_reg(io, HES_WCN_PARF_BASE + 0x1b0, &p.ltssm))
		return false;
	*out = p;
	return true;
}

bool
hes_wcn_pcie_census_phy(const struct hes_wcn_pcie_io *io, struct hes_wcn_phy *out)
{
	struct hes_wcn_phy p;
	if (!out || !read_reg(io, HES_WCN_PHY_BASE + HES_WCN_PHY_STATUS, &p.status) ||
	    !read_reg(io, HES_WCN_PHY_BASE + HES_WCN_PHY_POWER_DOWN, &p.power_down))
		return false;
	/* QMP PHYSTATUS deasserts at lock. SW_PWRDN is active low. */
	p.powered = (p.power_down & 1U) != 0;
	p.locked = p.powered && !(p.status & (1U << HES_WCN_PHY_STATUS_BIT));
	*out = p;
	return true;
}

bool
hes_wcn_pcie_link_up(const struct hes_wcn_pcie_io *io)
{
	struct hes_wcn_pcie_clocks clocks;
	struct hes_wcn_phy phy;
	struct hes_wcn_parf parf;
	uint32_t debug, link, buses;
	/* Never touch DBI until the local blocks and LTSSM are running.
	 * Require DWC link up, no training, DLL active and bus 1 downstream. */
	return hes_wcn_pcie_census_clocks(io, &clocks) && clocks.link &&
	       hes_wcn_pcie_census_phy(io, &phy) && phy.locked &&
	       hes_wcn_pcie_census_parf(io, &parf) && (parf.ltssm & (1U << 8)) &&
	       read_reg(io, HES_WCN_DM_CORE_BASE + 0x72c, &debug) &&
	       (debug & ((1U << 29) | (1U << 4))) == (1U << 4) &&
	       read_reg(io, HES_WCN_DM_CORE_BASE + 0x80, &link) &&
	       (link & (1U << 29)) && !(link & (1U << 27)) &&
	       read_reg(io, HES_WCN_DM_CORE_BASE + 0x18, &buses) &&
	       (buses & 0xffffU) == HES_WCN_EP_RID && (buses & 0xff0000U);
}

/* Check a simple address-matched outbound translation. MEM may cover the
 * entire bridge window. Reject shift mode, remapping and extended limits. */
static bool
atu_matches(const struct hes_wcn_pcie_io *io, const struct hes_wcn_atu *a,
            uint32_t *ctrl2)
{
	const uint64_t addr = HES_WCN_IATU_BASE + a->offset;
	uint32_t type, low, high, last, target, target_hi;
	if (!read_reg(io, addr, &type) || type != a->ctrl1 ||
	    !read_reg(io, addr + 4, ctrl2) || (*ctrl2 && *ctrl2 != a->ctrl2) ||
	    !read_reg(io, addr + 8, &low) || !read_reg(io, addr + 12, &high) ||
	    !read_reg(io, addr + 16, &last) || !read_reg(io, addr + 20, &target) ||
	    !read_reg(io, addr + 24, &target_hi) ||
	    high != a->base_high || target_hi != a->target_high)
		return false;
	if (type == HES_WCN_CFG0)
		return low == a->base_low && target == a->target_low && last == a->limit;
	return low <= a->base_low && last >= a->limit && target == low;
}

static bool
read_header(const struct hes_wcn_pcie_io *io, struct hes_wcn_endpoint *ep)
{
	uint8_t header[HES_WCN_PCI_HEADER_BYTES] = {0};
	uint32_t fields[6];
	/* Only request the first six dwords. In particular, avoid the rest
	 * of the config page on an absent or unrelated function. */
	for (unsigned i = 0; i < 6; ++i) {
		if (!read_reg(io, HES_WCN_CFG0_BASE + 4U * i, &fields[i]))
			return false;
		if (i == 0 && fields[0] != (HES_WCN_DEVICE_ID << 16 | HES_WCN_VENDOR_ID))
			return false;
		for (unsigned j = 0; j < 4; ++j)
			header[4 * i + j] = (uint8_t)(fields[i] >> (8 * j));
	}
	if (!hes_wcn_pci_header(header, sizeof(header)))
		return false;
	*ep = (struct hes_wcn_endpoint){fields[0], fields[2], fields[1] & 0xffffU,
	                               fields[4], fields[5]};
	return true;
}

bool
hes_wcn_pcie_cfg0(const struct hes_wcn_pcie_io *io, struct hes_wcn_endpoint *out)
{
	struct hes_wcn_atu a;
	uint32_t saved;
	if (!out || !hes_wcn_pcie_link_up(io) ||
	    !hes_wcn_iatu(HES_WCN_OUTBOUND, 0, HES_WCN_CFG0, HES_WCN_CFG0_BASE,
	                  HES_WCN_EP_RID << 16, 4096, &a) || !atu_matches(io, &a, &saved))
		return false;

	const uint64_t ctrl = HES_WCN_IATU_BASE + a.offset + 4;
	const bool borrow = saved != a.ctrl2;
	if (borrow && (!io->write || !io->write(io->ctx, ctrl, a.ctrl2)))
		return false;
	struct hes_wcn_endpoint ep;
	uint32_t check;
	bool ok = read_reg(io, ctrl, &check) && check == a.ctrl2 &&
	          hes_wcn_pcie_link_up(io) && read_header(io, &ep);
	if (borrow && (!io->write(io->ctx, ctrl, saved) ||
	               !read_reg(io, ctrl, &check) || check != saved))
		return false;
	if (ok)
		*out = ep;
	return ok;
}

bool
hes_wcn_pcie_bar0_ready(const struct hes_wcn_pcie_io *io, const struct hes_wcn_endpoint *ep)
{
	struct hes_wcn_atu a;
	uint32_t cmd, bridge, ctrl;
	const uint64_t base = HES_WCN_OBSERVED_EP_BASE;
	const uint32_t size = HES_WCN_OBSERVED_EP_SIZE;
	/* Only the observed non-prefetchable aperture, with memory decoding
	 * already enabled at both ends and the bridge forwarding its full span. */
	if (!ep || ep->id != (HES_WCN_DEVICE_ID << 16 | HES_WCN_VENDOR_ID) ||
	    ep->class_rev >> 8 != HES_WCN_CLASS || !(ep->command & 2U) ||
	    !(ep->bar0 == base || (ep->bar0 == base + 4 && ep->bar1 == 0)) ||
	    !hes_wcn_pcie_link_up(io) ||
	    !read_reg(io, HES_WCN_DM_CORE_BASE + 4, &cmd) || !(cmd & 2U) ||
	    !read_reg(io, HES_WCN_DM_CORE_BASE + 0x20, &bridge) ||
	    ((bridge & 0xfff0U) << 16) > base ||
	    (bridge | 0xfffffU) < base + size - 1)
		return false;
	return hes_wcn_iatu(HES_WCN_OUTBOUND, 1, HES_WCN_MEM, base, base, size, &a) &&
	       atu_matches(io, &a, &ctrl) && ctrl == a.ctrl2;
}

bool
hes_wcn_mhi_bhi_read_state(const struct hes_wcn_pcie_io *io, uint32_t span,
                            struct hes_wcn_mhi_bhi *out)
{
	const uint64_t bar = HES_WCN_OBSERVED_EP_BASE;
	struct hes_wcn_mhi_bhi s;
	/* MHISTATUS, BHIOFF. Check the entire BHI footprint up to and
	 * including ERRCODE before following the device-supplied offset. */
	if (!out || span < 0x4c || span > HES_WCN_OBSERVED_EP_SIZE ||
	    !read_reg(io, bar + 0x48, &s.mhi_status) ||
	    !hes_wcn_mhi_state(s.mhi_status, &s.state) ||
	    !read_reg(io, bar + 0x28, &s.bhi_offset) || s.bhi_offset < 0x80 ||
	    (s.bhi_offset & 3U) || s.bhi_offset > span - 0x34)
		return false;
	const uint64_t bhi = bar + s.bhi_offset;
	uint32_t image_tx;
	if (!read_reg(io, bhi + 0x28, &s.exec_env) ||
	    !read_reg(io, bhi + 0x18, &image_tx) ||
	    !read_reg(io, bhi + 0x2c, &s.status) ||
	    !read_reg(io, bhi + 0x30, &s.error_code))
		return false;
	s.image_id = image_tx & 0x3fffffffU;
	*out = s;
	return true;
}

/* Never allocate from a snapshot of the shared stream table. Require two
 * exact, exclusive routes and leave SMR/S2CR untouched. A masked alias,
 * even on a different bank, makes ownership ambiguous. */
static bool
wcn_routes(const struct hes_wcn_pcie_io *io, uint32_t streams, uint32_t bank)
{
	uint32_t seen = 0;
	for (uint32_t i = 0; i < streams; ++i) {
		uint32_t smr, s2cr;
		if (!read_reg(io, HES_WCN_SMMU_BASE + 0x800 + 4 * i, &smr))
			return false;
		if (!(smr & BIT31))
			continue;
		if (!read_reg(io, HES_WCN_SMMU_BASE + 0xc00 + 4 * i, &s2cr))
			return false;
		uint32_t compare = ~(smr >> 16) & 0x7fffU;
		bool rc = !((smr ^ HES_WCN_RC_SID) & compare);
		bool ep = !((smr ^ HES_WCN_EP_SID) & compare);
		bool routed = !(s2cr & (3U << 16)) && (s2cr & 0xffU) == bank;
		if (!rc && !ep) {
			if (routed)
				return false;
			continue;
		}
		uint32_t bit = rc ? 1 : 2;
		if (!routed || (seen & bit) || smr != (BIT31 | (rc ? HES_WCN_RC_SID : HES_WCN_EP_SID)))
			return false;
		seen |= bit;
	}
	return seen == 3;
}

bool
hes_wcn_smmu_stage1(const struct hes_wcn_pcie_io *io, const struct hes_wcn_stage1 *s)
{
	const uint64_t base = HES_WCN_SMMU_BASE;
	uint32_t cr0, id0, id1, id2;
	if (!io || !io->write || !s || !s->asid || s->asid > 255 ||
	    !s->ttbr0 || (s->ttbr0 & 0xfffU) || (s->ttbr0 >> 40) ||
	    !read_reg(io, base, &cr0) || (cr0 & 9U) ||
	    !read_reg(io, base + 0x20, &id0) || !(id0 & (1U << 30)) || !(id0 & (1U << 27)) ||
	    !read_reg(io, base + 0x24, &id1) || (id1 & BIT31) ||
	    !read_reg(io, base + 0x28, &id2) || !(id2 & (1U << 12)) || ((id2 >> 4) & 15U) < 2)
		return false;
	uint32_t streams = id0 & 0xffU, banks = id1 & 0xffU;
	uint32_t pages = 2U << ((id1 >> 28) & 7U);
	if (streams < 2 || streams > 128 || banks < 3 || banks > pages ||
	    (pages + banks) * 4096U > HES_WCN_SMMU_SIZE || s->bank >= banks - 2 ||
	    s->bank < ((id1 >> 16) & 0xffU) || !wcn_routes(io, streams, s->bank))
		return false;

	const uint64_t cb = base + (pages + s->bank) * 4096U;
	const uint32_t tlbiasid = 0x610, tlbsync = 0x7f0, tlbstatus = 0x7f4;
	uint32_t v;
	if (!read_reg(io, cb, &v) || (v & 1U) ||
	    !read_reg(io, cb + tlbstatus, &v) || (v & 1U))
		return false;

	/* AArch64 S1, S2 bypass, TTBR1 walks disabled, 40-bit PA. Attr0 is
	 * Normal NC to match Stage's CPU mapping of shared DMA data. Attr1 is
	 * Device-nGnRE for the separately granted ITS doorbell page. Table walks
	 * are also NC/Outer Shareable, matching Stage's separate pinned tables. */
	const struct { uint64_t address; uint32_t value; } setup[] = {
		{ base + 0x1800 + 4 * s->bank, 1 },
		{ base + 0x1000 + 4 * s->bank, (1U << 16) | (15U << 12) | (3U << 8) },
		{ cb + 0x10, 2U | (7U << 15) },
		{ cb + 0x30, 28U | (2U << 12) | (1U << 23) },
		{ cb + 0x20, (uint32_t)s->ttbr0 },
		{ cb + 0x24, (uint32_t)(s->ttbr0 >> 32) | (s->asid << 16) },
		{ cb + 0x28, 0 }, { cb + 0x2c, 0 },
		{ cb + 0x38, HES_WCN_SMMU_MAIR0 }, { cb + 0x3c, 0 }
	};
	for (size_t i = 0; i < sizeof(setup) / sizeof(setup[0]); ++i)
		if (!io->write(io->ctx, setup[i].address, setup[i].value) ||
		    !read_reg(io, setup[i].address, &v) || v != setup[i].value)
			return false;
	if (!io->write(io->ctx, cb + tlbiasid, s->asid) || !io->write(io->ctx, cb + tlbsync, 1))
		return false;
	for (unsigned i = 0; i < 1000; ++i) {
		if (!read_reg(io, cb + tlbstatus, &v))
			return false;
		if (!(v & 1U)) {
			const uint32_t enable = (1U << 12) | (1U << 5) | 7U;
			return wcn_routes(io, streams, s->bank) && read_reg(io, cb, &v) && !(v & 1U) &&
			       io->write(io->ctx, cb, enable) && read_reg(io, cb, &v) && (v & 1U);
		}
	}
	return false;
}
