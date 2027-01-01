// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <stdint.h>

#include "HesWcn7850Pcie.h"
#include "HesWcn7850BtUart.h"
#include "HesWcn7850BtFw.h"
#include "HesWcn7850Fw.h"
#include "HesWcn7850Qmi.h"
#include "HesWcn7850Stage.h"
#include "HesHonorWifiLink.h"
#include "../BaldurMacos27Services/HesAppsSmmu.h"

extern "C" bool hes_display_first_flip_seen(void);
extern "C" void baldur_wifi_start(void);
extern "C" void baldur_bt_start(void);
extern "C" bool baldur_ethernet_wifi_attach(
    int (*output)(mbuf_t), int (*request)(unsigned long, void *),
    int (*kernelRequest)(unsigned long, void *, void *, uint32_t)) __attribute__((weak_import));

namespace {

// Each one-shot worker owns its mappings. Keep the requested bounds even
// when the VM16K mapping also covers unrelated devices on the same page.
class Windows {
	struct Window {
		IOMemoryMap *map;
		volatile uint32_t *words;
		uint64_t pa;
		uint32_t len;
		bool writable;
	};
	Window windows[8];
	unsigned used = 0;

	volatile uint32_t *word(uint64_t pa, bool write)
	{
		if (pa & 3U)
			return nullptr;
		for (unsigned i = 0; i < used; ++i) {
			Window &w = windows[i];
			if (pa >= w.pa && pa - w.pa <= w.len - 4 && (!write || w.writable))
				return w.words + (pa - w.pa) / 4;
		}
		return nullptr;
	}

public:
	Windows() = default;
	Windows(const Windows &) = delete;
	Windows &operator=(const Windows &) = delete;
	~Windows()
	{
		for (unsigned i = 0; i < used; ++i)
			OSSafeReleaseNULL(windows[i].map);
	}

	bool mapWindow(uint64_t pa, uint32_t len, bool writable = false)
	{
		constexpr uint64_t mask = 0x3FFFULL;
		if (used == sizeof(windows) / sizeof(windows[0]) || (pa & 3U) || len < 4)
			return false;
		const uint64_t skew = pa & mask;
		const uint64_t size = (skew + len + mask) & ~mask;
		IODeviceMemory *mem = IODeviceMemory::withRange(pa & ~mask, size);
		IOOptionBits flags = kIOMapAnywhere | kIOMapInhibitCache;
		if (!writable)
			flags |= kIOMapReadOnly;
		IOMemoryMap *mapping = mem ? mem->map(flags) : nullptr;
		OSSafeReleaseNULL(mem);
		if (!mapping || mapping->getLength() < size || !mapping->getVirtualAddress()) {
			OSSafeReleaseNULL(mapping);
			return false;
		}
		auto words = reinterpret_cast<volatile uint32_t *>(mapping->getVirtualAddress() + skew);
		windows[used++] = {mapping, words, pa, len, writable};
		return true;
	}

	static bool read(void *ctx, uint64_t pa, uint32_t *v)
	{
		auto p = static_cast<Windows *>(ctx)->word(pa, false);
		if (!p || !v)
			return false;
		uint32_t val;
		// Explicit non-writeback load so Gunyah Stage-2 sets ESR_EL2.ISV=1.
		__asm__ volatile("ldr %w0, [%1]" : "=r"(val) : "r"(p) : "memory");
		__asm__ volatile("dsb ld" ::: "memory");
		*v = val;
		return true;
	}

	static bool write(void *ctx, uint64_t pa, uint32_t v)
	{
		auto p = static_cast<Windows *>(ctx)->word(pa, true);
		if (!p)
			return false;
		__asm__ volatile("dsb sy" ::: "memory");
		__asm__ volatile("str %w0, [%1]" :: "r"(v), "r"(p) : "memory");
		__asm__ volatile("dsb sy" ::: "memory");
		return true;
	}
};

void gpio(const char *tag, unsigned pin)
{
	Windows bus;
	const uint64_t pa = HES_WCN_TLMM_BASE + pin * HES_WCN_TLMM_STRIDE;
	uint32_t cfg, io;
	if (bus.mapWindow(pa, 8) && Windows::read(&bus, pa, &cfg) && Windows::read(&bus, pa + 4, &io))
		printf("%s GPIO%u cfg=%08x io=%08x\n", tag, pin, cfg, io);
	else
		printf("%s GPIO%u unavailable\n", tag, pin);
}

void smmu(const char *tag, uint32_t sid)
{
	Windows bus;
	const uint64_t base = HES_WCN_SMMU_BASE;
	uint32_t cr0, id0;
	// Only GR0, normal 15-bit stream matching. NUMSMRG bounds both arrays.
	if (!bus.mapWindow(base, 0x1000) || !Windows::read(&bus, base, &cr0) ||
	    !Windows::read(&bus, base + 0x20, &id0) || (cr0 & 8U) ||
	    id0 == UINT32_MAX || !(id0 & (1U << 27)) || !(id0 & 0xffU)) {
		printf("%s SMMU sid=%04x unavailable\n", tag, sid);
		return;
	}
	unsigned count = 0;
	for (unsigned i = 0; i < (id0 & 0xffU); ++i) {
		uint32_t smr, s2cr;
		if (!Windows::read(&bus, base + 0x800 + i * 4, &smr) || smr == UINT32_MAX)
			break;
		const uint32_t mask = (smr >> 16) & 0x7fffU;
		if (!(smr >> 31) || ((smr ^ sid) & 0x7fffU & ~mask))
			continue;
		if (!Windows::read(&bus, base + 0xc00 + i * 4, &s2cr))
			break;
		if (++count <= 2)
			printf("%s SMMU sid=%04x slot=%u SMR=%08x S2CR=%08x\n", tag, sid, i, smr, s2cr);
	}
	if (count != 1)
		printf("%s SMMU sid=%04x matches=%u\n", tag, sid, count);
}

bool qtb()
{
	Windows bus;
	uint32_t clk, raw;
	if (bus.mapWindow(HES_WCN_GCC_QTB, 4) && Windows::read(&bus, HES_WCN_GCC_QTB, &clk) &&
	    !(clk >> 31) && bus.mapWindow(HES_WCN_QTB_BASE, HES_WCN_QTB_SIZE) &&
	    Windows::read(&bus, HES_WCN_QTB_BASE, &raw)) {
		printf("HES WIFI: QTB +0=%08x clk=%08x\n", raw, clk);
		return raw != UINT32_MAX;
	}
	printf("HES WIFI: QTB skipped (clock or mapping)\n");
	return false;
}

bool wifiProbe(uint32_t level)
{
	constexpr unsigned pins[] = {HES_WCN_GPIO_PERST, HES_WCN_GPIO_CLKREQ, HES_WCN_GPIO_WAKE,
	                             HES_WCN_GPIO_WLAN_EN, HES_WCN_GPIO_SW_CTRL, HES_WCN_GPIO_WLAN_SW_CTRL};
	for (unsigned pin : pins)
		gpio("HES WIFI:", pin);
	smmu("HES WIFI:", HES_WCN_RC_SID);
	smmu("HES WIFI:", HES_WCN_EP_SID);
	if (!qtb() && level == 3) {
		printf("HES WIFI: firmware boot requires a live QTB\n");
		return false;
	}

	Windows bus;
	hes_wcn_pcie_io io = {&bus, Windows::read, nullptr};
	hes_wcn_pcie_clocks clocks;
	if (!bus.mapWindow(HES_WCN_GCC_PCIE, 0x1020) || !hes_wcn_pcie_census_clocks(&io, &clocks)) {
		printf("HES WIFI: GCC unavailable\n");
		return false;
	}
	printf("HES WIFI: GCC RC=%08x PHY=%08x link_clocks=%u\n",
	       clocks.core_domain, clocks.phy_domain, unsigned(clocks.link));
	hes_wcn_parf parf;
	hes_wcn_phy phy;
	const bool haveParf = clocks.parf && bus.mapWindow(HES_WCN_PARF_BASE, HES_WCN_PARF_SIZE) &&
	                      hes_wcn_pcie_census_parf(&io, &parf);
	const bool havePhy = clocks.phy && bus.mapWindow(HES_WCN_PHY_BASE, HES_WCN_PHY_SIZE) &&
	                     hes_wcn_pcie_census_phy(&io, &phy);
	if (haveParf)
		printf("HES WIFI: PARF sys=%08x phy=%08x ltssm=%08x\n", parf.sys_ctrl, parf.phy_ctrl, parf.ltssm);
	else
		printf("HES WIFI: PARF skipped (clock or mapping)\n");
	if (havePhy)
		printf("HES WIFI: PHY status=%08x power_down=%08x lock=%u\n",
		       phy.status, phy.power_down, unsigned(phy.locked));
	else
		printf("HES WIFI: PHY skipped (clock or mapping)\n");
	if (level == 1)
		return false;

	if (!haveParf || !havePhy || !clocks.link || !phy.locked ||
	    !bus.mapWindow(HES_WCN_DM_CORE_BASE, 0x1000) || !hes_wcn_pcie_link_up(&io)) {
		printf("HES WIFI: CFG0 skipped (RC off, PHY unlocked or link down)\n");
		return false;
	}
	// Exclusive early boot probe. Only iATU can be written, never config or BAR0.
	io.write = Windows::write;
	hes_wcn_endpoint ep;
	if (!bus.mapWindow(HES_WCN_IATU_BASE, HES_WCN_IATU_SIZE, true) ||
	    !bus.mapWindow(HES_WCN_CFG0_BASE, 4096) || !hes_wcn_pcie_cfg0(&io, &ep)) {
		printf("HES WIFI: CFG0 unavailable or endpoint mismatch\n");
		return false;
	}
	printf("HES WIFI: VID=%04x DID=%04x class=%06x BAR0=%08x\n",
	       ep.id & 0xffffU, ep.id >> 16, ep.class_rev >> 8, ep.bar0);
	// Limit device-supplied BHI offsets to the first VM page.
	constexpr uint32_t span = 0x4000;
	hes_wcn_mhi_bhi state;
	if (!bus.mapWindow(HES_WCN_OBSERVED_EP_BASE, span) || !hes_wcn_pcie_bar0_ready(&io, &ep) ||
	    !hes_wcn_mhi_bhi_read_state(&io, span, &state)) {
		printf("HES WIFI: BAR0 forwarding or MHI/BHI unavailable\n");
		return false;
	}
	printf("HES WIFI: MHI=%08x state=%u BHI ee=%x image_id=%x status=%08x error=%08x\n",
	       state.mhi_status, unsigned(state.state), state.exec_env, state.image_id,
	       state.status, state.error_code);
	if (level == 3 && state.state != HES_MHI_RESET && state.state != HES_MHI_BHI) {
		printf("HES WIFI: refusing firmware boot outside RESET/BHI\n");
		return false;
	}
	return true;
}

bool wifiBoot(hes_wcn_wifi_stage &stage)
{
	hes_wcn_fw_plan plan;
	if (!hes_wcn_fw_prepare(&stage.images, &plan) ||
	    stage.client.m3_dma != plan.m3.dma || stage.client.m3_size != plan.m3.size ||
	    !hes_wcn_fw_init(&stage.runtime, &plan, stage.rings)) {
		printf("HES WIFI: invalid kiwi_v2 image, M3 mapping or DMA rings\n");
		return false;
	}
	if (!wifiProbe(3))
		return false;

	// claim() holds both streams quiesced and reserves the bank and ASID.
	// The PCIe helper checks both exact SIDs, excludes shared and DPU banks,
	// then uses only CB_TLBIASID, CB_TLBSYNC and bounded CB_TLBSTATUS polling.
	Windows bus;
	const hes_wcn_pcie_io io = {&bus, Windows::read, Windows::write};
	{
		HesAppsSmmuGuard owner;
		if (!owner || !bus.mapWindow(HES_WCN_SMMU_BASE, HES_WCN_SMMU_SIZE, true) ||
		    !hes_wcn_smmu_stage1(&io, &stage.translation)) {
			printf("HES WIFI: Apps SMMU Stage-1 rejected bank=%u ASID=%u\n",
			       stage.translation.bank, stage.translation.asid);
			return false;
		}
	}
	const size_t server = stage.boot(stage.ipcr.ctx, &plan, &stage.runtime);
	if (!server || server > stage.ipcr.rx_cap) {
		printf("HES WIFI: kiwi_v2 boot or WLFW discovery failed\n");
		return false;
	}
	if (!hes_wcn_fw_wlfw(&stage.runtime, &stage.client, &stage.ipcr, server)) {
		printf("HES WIFI: WLFW handshake failed phase=%x error=%u\n",
		       unsigned(stage.runtime.qmi.phase), unsigned(stage.runtime.qmi.error));
		return false;
	}
	if (!stage.output) {
		printf("HES WIFI: WLFW control ready; WMI/HTT data path unavailable\n");
		return false;
	}
	return baldur_ethernet_wifi_attach(stage.output, stage.request, stage.kernel_request);
}

void wifi(uint32_t level)
{
	if (level != 3) {
		wifiProbe(level);
		return;
	}
	auto stage = hes_wcn_staged_kiwi_v2 ? hes_wcn_staged_kiwi_v2() : nullptr;
	if (!stage) {
		printf("HES WIFI: no kiwi_v2 firmware stage linked or available\n");
		return;
	}
	if (!baldur_ethernet_wifi_attach) {
		printf("HES WIFI: Ethernet attach hook unavailable\n");
		return;
	}
	if (!stage->claim || !stage->boot || !stage->finish || !stage->ipcr.exchange ||
	    !stage->ipcr.tx || !stage->ipcr.tx_cap || !stage->ipcr.rx || !stage->ipcr.rx_cap ||
	    !stage->client.bdf || !stage->client.bdf_size) {
		printf("HES WIFI: incomplete kiwi_v2 stage\n");
		return;
	}
	void *ctx = stage->ipcr.ctx;
	if (!stage->claim(ctx)) {
		printf("HES WIFI: exclusive stream and context claim failed\n");
		return;
	}
	const bool attached = wifiBoot(*stage);
	stage->finish(ctx, attached);
	printf("HES WIFI: kiwi_v2 %s\n", attached ? "attached to en0" : "not attached");
}

bool mapUart(Windows &bus, bool probe)
{
	return bus.mapWindow(HES_WCN_GCC_QUP3, 0x20) && bus.mapWindow(HES_WCN_GCC_SE5, 4) &&
	       bus.mapWindow(HES_WCN_QUP3_BASE, HES_WCN_QUP3_SIZE) &&
	       bus.mapWindow(HES_WCN_BT_UART_BASE, HES_WCN_BT_UART_SIZE, probe);
}

void sleepMs(void *, unsigned ms)
{
	IOSleep(ms);
}

void bluetooth(uint32_t level)
{
	hes_wcn_bt_setup setup = {};
	const hes_wcn_bt_stage *stage = nullptr;
	if (level == 3) {
		stage = hes_wcn_staged_hmtbtfw20 ? hes_wcn_staged_hmtbtfw20() : nullptr;
		if (!stage) {
			printf("HES BT: no validated hmtbtfw20/hmtnv20 stage with UART lifecycle available\n");
			return;
		}
		if (!stage->set_rate || !stage->nvm || !stage->nvm_size ||
		    !stage->lifecycle.stop || !stage->lifecycle.restart ||
		    !hes_wcn_bt_setup_init(&setup, stage->file, stage->size,
		                           stage->nvm, stage->nvm_size)) {
			printf("HES BT: invalid hmtbtfw20/hmtnv20 image or missing UART lifecycle/rate hook\n");
			return;
		}
	}
	for (unsigned pin = HES_WCN_GPIO_BT_CTS; pin <= HES_WCN_GPIO_BT_RX; ++pin)
		gpio("HES BT:", pin);
	smmu("HES BT:", HES_WCN_QUP3_SID);
	{
		Windows bus;
		const hes_wcn_bt_io io = {&bus, Windows::read, nullptr, nullptr};
		hes_wcn_bt_census c;
		if (!mapUart(bus, false) || !hes_wcn_bt_census_read(&io, &c)) {
			printf("HES BT: QUP3/SE5 unavailable\n");
			return;
		}
		printf("HES BT: QUP3 ver=%08x clocks=%u/%u SE5 fw=%08x uart=%u status=%08x\n",
		       c.version, unsigned(c.wrapper_on), unsigned(c.se_on), c.firmware,
		       unsigned(c.uart), c.status);
		if (c.se_on)
			printf("HES BT: clk=%x/%x dma=%x fifo=%x/%x ready=%u\n",
			       c.m_clk, c.s_clk, c.dma, c.tx_fifo, c.rx_fifo, unsigned(c.ready));
		if (level == 1)
			return;
		if (!c.ready) {
			if (level == 2)
				printf("HES BT: HCI Reset skipped (SE5 clock, mode or FIFO)\n");
			else
				printf("HES BT: download skipped (%s)\n", !c.wrapper_on || !c.se_on ?
				       "QUP3/SE5 clocks off" : "SE5 UART FIFO not ready");
			return;
		}
	}
	// Release the read-only mapping before remapping SE5 for the probe.
	Windows bus;
	const hes_wcn_bt_io io = {&bus, Windows::read, Windows::write, sleepMs};
	if (stage) {
		// Owner stop/restart bracket the single local rate change; setup
		// rechecks the inherited FIFO UART and validates every event.
		if (mapUart(bus, true) &&
		    hes_wcn_bt_setup_run(&setup, &io, stage->set_rate, &stage->lifecycle))
			printf("HES BT: hmtbtfw20/hmtnv20 setup complete\n");
		else
			printf("HES BT: hmtbtfw20/hmtnv20 setup failed phase=%u\n",
			       unsigned(setup.phase));
		return;
	}
	hes_wcn_bt_complete event;
	const auto rc = mapUart(bus, true) ? hes_wcn_bt_reset_probe(&io, &event) : HES_BT_SKIPPED;
	if (rc == HES_BT_COMPLETE)
		printf("HES BT: HCI Reset complete ncmd=%u status=%02x\n", unsigned(event.ncmd), unsigned(event.status));
	else
		printf("HES BT: HCI Reset %s\n", rc == HES_BT_TIMEOUT ? "timeout" :
		       rc == HES_BT_SKIPPED ? "skipped" : "I/O error");
}

struct Job {
	uint32_t started, level;
};
Job wifiJob, btJob;

void worker(void *arg, wait_result_t)
{
	Job *job = static_cast<Job *>(arg);
	for (unsigned i = 0; i < 200 && !hes_display_first_flip_seen(); ++i)
		IOSleep(50);
	if (job == &wifiJob)
		wifi(job->level);
	else
		bluetooth(job->level);
	thread_terminate(current_thread());
}

void start(Job &job, const char *bootArg, const char *tag)
{
	if (__atomic_exchange_n(&job.started, 1U, __ATOMIC_ACQ_REL))
		return;
	if (!PE_parse_boot_argn(bootArg, &job.level, sizeof(job.level)) ||
	    !job.level || job.level > 3)
		return;
	thread_t thread = THREAD_NULL;
	if (kernel_thread_start(&worker, &job, &thread) == KERN_SUCCESS)
		thread_deallocate(thread);
	else
		printf("%s worker start failed\n", tag);
}
} // namespace

extern "C" void baldur_wifi_start(void)
{
	if (hes_honor_wifi_link_start()) return;
	start(wifiJob, "hes-wifi", "HES WIFI:");
}

extern "C" void baldur_bt_start(void)
{
	start(btJob, "hes-bt", "HES BT:");
}
