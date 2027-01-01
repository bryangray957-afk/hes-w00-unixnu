// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <string.h>

#include "HesUcsiProto.h"
#include "HesUsbHostApple.h"
#include "HesUsbHostXhci.h"
#include "../BaldurMacos27Services/HesAppsSmmu.h"

extern "C" {
bool hes_display_first_flip_seen(void);
bool hes_panel_dark_get(void) __attribute__((weak_import));
int hes_usb_cdc_ready(void) __attribute__((weak_import));
void hes_usb_cdc_quiesce(void) __attribute__((weak_import));
int baldur_spmi_read8(uint32_t bus, uint32_t ppid, uint8_t reg, uint8_t *val_out) __attribute__((weak_import));
int baldur_spmi_write8(uint32_t bus, uint32_t ppid, uint8_t reg, uint8_t val) __attribute__((weak_import));
int hes_spmi_channel_info(uint32_t bus, uint32_t ppid, uint32_t *apid_out, uint32_t *owner_out) __attribute__((weak_import));
int hes_soccp_usb_register(uint32_t owner, void (*on_state)(void *, bool),
                           void (*on_rx)(void *, const uint8_t *, uint32_t), void *ctx) __attribute__((weak_import));
int hes_soccp_usb_send(const void *data, uint32_t len) __attribute__((weak_import));
bool hes_soccp_usb_is_up(void) __attribute__((weak_import));
bool hes_power_usb_vbus_sample(bool *online_out, uint32_t *mv_out, uint32_t *ma_out) __attribute__((weak_import));
int hes_honor_usb_enter_host(void);
void baldur_usb_dp_start(void);
}

namespace {
uint32_t started, mode, cdcArg;
uint32_t honorSsArg;
uint32_t ucsiArg = 1U;
uint32_t repeaterArg = 0U;
constexpr uint32_t kPolls = 1000;
constexpr uint32_t kPortLimit = 16;

struct Window {
	IOMemoryMap *map = nullptr;
	volatile uint32_t *words = nullptr;
	uint32_t bytes = 0;
	bool writable = false;

	~Window() { OSSafeReleaseNULL(map); }
};

/* Kept alive for the lifetime of AppleUSBXHCI in mode 3. */
Window gHostCore;
Window gHostQscratch;
Window gHostGcc;
Window gHostHsPhy;
Window gHostSmmu;
IOBufferMemoryDescriptor *gSmmuL1Table = nullptr;
uint32_t gSmmuInfo = 0U;

/* Shared SOCCP UCSI RX queue (producer: HesPower worker, consumer: HesUsbHost worker). */
IOLock *gUcsiLock = nullptr;
bool gUcsiLinkUp = false;
bool gUcsiLinkDirty = false;
struct UcsiRxSlot {
	uint8_t data[HES_UCSI_MAX_MSG];
	uint32_t len;
	bool used;
};
UcsiRxSlot gUcsiRx[4];
unsigned gUcsiRxHead = 0U;
unsigned gUcsiRxTail = 0U;
hes_ucsi_client gUcsi;
hes_typec_state gTypec;

bool mapWindow(Window &w, uint64_t pa, uint32_t bytes, bool writable = false)
{
	if (w.words)
		return true;
	constexpr uint64_t mask = 0x3FFFULL;
	const uint64_t skew = pa & mask;
	const uint64_t size = (skew + bytes + mask) & ~mask;
	IOOptionBits options = kIOMapAnywhere | kIOMapInhibitCache;
	if (!writable)
		options |= kIOMapReadOnly;
	IODeviceMemory *mem = IODeviceMemory::withRange(pa & ~mask, size);
	w.map = mem ? mem->map(options) : nullptr;
	OSSafeReleaseNULL(mem);
	if (!w.map || !w.map->getVirtualAddress() || w.map->getLength() < size)
		return false;
	w.words = reinterpret_cast<volatile uint32_t *>(w.map->getVirtualAddress() + skew);
	w.bytes = bytes;
	w.writable = writable;
	return true;
}

uint32_t read32(void *context, uint32_t off)
{
	const auto &w = *static_cast<const Window *>(context);
	if ((off & 3u) || off / 4 >= w.bytes / 4)
		return UINT32_MAX;
	volatile uint32_t *addr = &w.words[off / 4];
	uint32_t v;
#if defined(__aarch64__)
	// Explicit non-writeback load so Gunyah Stage-2 sets ESR_EL2.ISV=1.
	__asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(addr) : "memory");
	__asm__ volatile("dsb ld" ::: "memory");
#else
	v = *addr;
#endif
	return v;
}

void write32(void *context, uint32_t off, uint32_t value)
{
	const auto &w = *static_cast<const Window *>(context);
	if (!w.writable || (off & 3u) || off / 4 >= w.bytes / 4)
		return;
	volatile uint32_t *addr = &w.words[off / 4];
#if defined(__aarch64__)
	__asm__ volatile("dsb sy" ::: "memory");
	__asm__ volatile("str %w0, [%1]" :: "r"(value), "r"(addr) : "memory");
	__asm__ volatile("dsb sy" ::: "memory");
#else
	*addr = value;
#endif
}

void delay(void *)
{
	IOSleep(1);
}

bool powered()
{
	// Same inherited power/clock prerequisites as the early console.
	Window gcc;
	if (!mapWindow(gcc, HES_USB_GCC_BASE + 0x39000u, 0x1c))
		return false;
	const uint32_t gdsc = read32(&gcc, 4);
	return (gdsc & 0x80000001u) == 0x80000000u && !(read32(&gcc, 0x18) & (1u << 31));
}

void phyCensus()
{
	Window qmp, usb2, gpio;
	// First qcom,qmp-phy-reg-offset in the live FDT is PCS status.
	if (mapWindow(qmp, HES_QMP_BASE, HES_QMP_BYTES))
		printf("HES USBHOST: QMP PCS_STATUS1=%08x\n", read32(&qmp, 0x1e14));
	else
		printf("HES USBHOST: QMP map failed\n");
	if (mapWindow(usb2, HES_EUSB2_BASE, HES_EUSB2_BYTES))
		printf("HES USBHOST: eUSB2 UTMI_CTRL0=%08x CTRL5=%08x CFG0=%08x\n",
		       read32(&usb2, 0x3c), read32(&usb2, 0x50), read32(&usb2, 0x94));
	else
		printf("HES USBHOST: eUSB2 map failed\n");
	const uint64_t pin = 0x0F100000ULL + HES_USB_PORTSELECT_GPIO * 0x1000u;
	if (mapWindow(gpio, pin, 8))
		printf("HES USBHOST: TLMM GPIO60 CFG=%08x IO=%08x\n", read32(&gpio, 0), read32(&gpio, 4));
	else
		printf("HES USBHOST: GPIO60 map failed\n");
	if (baldur_spmi_read8 && hes_spmi_channel_info) {
		uint32_t apid = 0U, owner = 0xFFU;
		const int crc = hes_spmi_channel_info(HES_EUSB2_REPEATER_BUS, HES_EUSB2_REPEATER_PPID, &apid, &owner);
		if (crc == 0) {
			uint8_t r04 = 0, r05 = 0, r08 = 0, r46 = 0, re8 = 0, red = 0;
			(void)baldur_spmi_read8(HES_EUSB2_REPEATER_BUS, HES_EUSB2_REPEATER_PPID, 0x04U, &r04);
			(void)baldur_spmi_read8(HES_EUSB2_REPEATER_BUS, HES_EUSB2_REPEATER_PPID, 0x05U, &r05);
			(void)baldur_spmi_read8(HES_EUSB2_REPEATER_BUS, HES_EUSB2_REPEATER_PPID, HES_REPEATER_REG_STATUS, &r08);
			(void)baldur_spmi_read8(HES_EUSB2_REPEATER_BUS, HES_EUSB2_REPEATER_PPID, HES_REPEATER_REG_EN_CTL1, &r46);
			(void)baldur_spmi_read8(HES_EUSB2_REPEATER_BUS, HES_EUSB2_REPEATER_PPID, HES_REPEATER_REG_FORCE_EN5, &re8);
			(void)baldur_spmi_read8(HES_EUSB2_REPEATER_BUS, HES_EUSB2_REPEATER_PPID, HES_REPEATER_REG_FORCE_VAL5, &red);
			printf("HES USBHOST: PMIH010X b%u:0x%03x apid=%u owner=%u type=%02x sub=%02x "
			       "st=%02x en=%02x fe5=%02x fv5=%02x (read-only)\n",
			       HES_EUSB2_REPEATER_BUS, HES_EUSB2_REPEATER_PPID, apid, owner,
			       r04, r05, r08, r46, re8, red);
		} else {
			printf("HES USBHOST: PMIH010X b%u:0x%03x missing rc=%d\n",
			       HES_EUSB2_REPEATER_BUS, HES_EUSB2_REPEATER_PPID, crc);
		}
	} else {
		printf("HES USBHOST: PMIH010X census skipped: SPMI unavailable\n");
	}
}

// Inspect the inherited V500 mapping only. Never claim a stream or change
// another driver's translation state. Zero means no proven physical DMA.
uint64_t smmuDmaMask()
{
	HesAppsSmmuGuard owner;
	if (!owner) return 0;
	Window smmu;
	if (!mapWindow(smmu, HES_USB_SMMU_BASE, HES_USB_SMMU_BYTES)) {
		printf("HES USBHOST: SMMU map failed\n");
		return 0;
	}
	const uint32_t cr0 = read32(&smmu, 0), id0 = read32(&smmu, 0x20);
	const uint32_t id1 = read32(&smmu, 0x24), id2 = read32(&smmu, 0x28);
	const uint32_t streams = id0 & 255u;
	if (id0 == UINT32_MAX || !(id0 & (1u << 27)) || !streams) {
		printf("HES USBHOST: SMMU invalid ID0=%08x\n", id0);
		return 0;
	}
	const bool extended = (id0 & (1u << 8)) && (cr0 & (1u << 3));
	uint32_t matches = 0, slot = UINT32_MAX, smr = 0, s2cr = 0;
	for (uint32_t i = 0; i < streams; ++i) {
		const uint32_t entry = read32(&smmu, 0x800 + 4 * i);
		const uint32_t mask = (entry >> 16) & (extended ? 0xffffu : 0x7fffu);
		if (((entry ^ HES_USB_SID) & 0xffffu & ~mask) != 0)
			continue;
		const uint32_t route = read32(&smmu, 0xc00 + 4 * i);
		if (extended ? !(route & (1u << 10)) : !(entry & (1u << 31)))
			continue;
		++matches;
		slot = i;
		smr = entry;
		s2cr = route;
	}
	printf("HES USBHOST: SMMU SID=0x%x matches=%u slot=%x SMR=%08x S2CR=%08x\n",
	       HES_USB_SID, matches, slot, smr, s2cr);
	if (matches != 1 || smr != (0x80000000u | HES_USB_SID) || (cr0 & 9u) ||
	    !(id0 & (1u << 30)) || (id1 & (1u << 31)) || !(id2 & (1u << 12)))
		return 0;

	const uint32_t type = (s2cr >> 16) & 3u;
	if (type == 0) {
		// A stage-1 context with translation disabled and stage 2 bypassed.
		const uint32_t bank = s2cr & 255u, banks = id1 & 255u;
		const uint32_t pages = 2u << ((id1 >> 28) & 7u);
		if (bank >= banks || bank < ((id1 >> 16) & 255u) || banks > pages ||
		    (pages + banks) * 4096u > HES_USB_SMMU_BYTES ||
		    ((read32(&smmu, 0x1000 + 4 * bank) >> 16) & 3u) != 1 ||
		    !(read32(&smmu, 0x1800 + 4 * bank) & 1u) ||
		    (read32(&smmu, (pages + bank) * 4096u) & 1u))
			return 0;
	} else if (type != 1) {
		return 0;
	}
	constexpr uint32_t widths[] = {32, 36, 40, 42, 44, 48};
	uint32_t bits = 48;
	for (unsigned shift = 0; shift <= 8; shift += 4) {
		const uint32_t code = (id2 >> shift) & 15u;
		if (code >= 6)
			return 0;
		if (widths[code] < bits)
			bits = widths[code];
	}
	return (1ULL << bits) - 1;
}

void logPorts(const hes_xhci &hc)
{
	uint32_t cmd, sts;
	if (!hes_xhci_status(&hc, &cmd, &sts)) {
		printf("HES USBHOST: unavailable xHCI status\n");
		return;
	}
	printf("HES USBHOST: xHCI op=%x USBCMD=%08x USBSTS=%08x ports=%u\n",
	       hc.caps.op, cmd, sts, hc.caps.ports);
	for (uint32_t i = 1; i <= hc.caps.ports && i <= kPortLimit; ++i) {
		hes_xhci_port p;
		uint32_t raw;
		if (!hes_xhci_read_port(&hc, i, &raw, &p)) {
			printf("HES USBHOST: port %u unavailable\n", i);
			continue;
		}
		printf("HES USBHOST: port %u PORTSC=%08x CCS=%d PED=%d OCA=%d PR=%d PP=%d "
		       "speed=%u PLS=%u change=%x\n", i, raw, p.connected, p.enabled,
		       p.overcurrent, p.resetting, p.powered, p.speed_id, p.link_state, p.changes);
	}
}

bool probe(Window &core, hes_xhci &hc)
{
	const hes_xhci_io io = {&core, read32, core.writable ? write32 : nullptr, delay};
	const bool ok = hes_xhci_probe(&hc, &io);
	const uint32_t *r = hc.raw;
	printf("HES USBHOST: xHCI CAPLENGTH=%02x v=%04x HCSPARAMS1-3=%08x/%08x/%08x "
	       "HCCPARAMS1-2=%08x/%08x DBOFF=%x RTSOFF=%x\n",
	       r[0] & 255u, r[0] >> 16, r[1], r[2], r[3], r[4], r[7], r[5], r[6]);
	if (!ok)
		printf("HES USBHOST: invalid xHCI layout, skipping operational registers\n");
	return ok;
}

// This stage only probes the root hub. Stop and reset before releasing
// any controller-visible memory, even when the run or completion timed out.
void testHost(const hes_xhci &hc, uint32_t addressBits)
{
	if (!hes_xhci_reset(&hc, kPolls)) {
		printf("HES USBHOST: halt/reset or controller-ready timeout\n");
		return;
	}
	const size_t bytes = hes_xhci_dma_bytes(&hc.caps);
	uint64_t mask = smmuDmaMask();
	if (!bytes || !mask || addressBits < 32 || addressBits > 64) {
		printf("HES USBHOST: DMA refused, identity=%d width=%u scratchpads=%u\n",
		       mask != 0, addressBits, hc.caps.scratchpads);
		logPorts(hc);
		return;
	}
	if (addressBits < 64)
		mask &= (1ULL << addressBits) - 1;
	if (!hc.caps.ac64)
		mask &= UINT32_MAX;

	const IOOptionBits options = static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous) |
	    static_cast<IOOptionBits>(kIODirectionInOut) | static_cast<IOOptionBits>(kIOMemoryMapperNone) |
	    static_cast<IOOptionBits>(kIOMapInhibitCache);
	IOBufferMemoryDescriptor *dma = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
	    kernel_task, options, bytes, mask & ~0x3FFFULL);
	if (!dma || dma->prepare(kIODirectionInOut) != kIOReturnSuccess) {
		printf("HES USBHOST: DMA allocation/prepare failed\n");
		OSSafeReleaseNULL(dma);
		return;
	}
	IOByteCount contiguous = 0;
	const uint64_t pa = dma->getPhysicalSegment(0, &contiguous, kIOMemoryMapperNone);
	auto *words = static_cast<volatile uint32_t *>(dma->getBytesNoCopy());
	hes_xhci_rings rings;
	if (contiguous < bytes || pa > mask || bytes - 1 > mask - pa ||
	    !hes_xhci_setup(&hc, &rings, pa, words, bytes)) {
		printf("HES USBHOST: invalid DMA segment or xHCI ring setup failed\n");
	} else {
		const bool running = hes_xhci_run(&hc, kPolls);
		const bool completed = running && hes_xhci_noop(&hc, &rings, kPolls);
		printf("HES USBHOST: interrupter 0 polled, run=%d No-Op=%d\n", running, completed);
		if (running)
			IOSleep(100);
		logPorts(hc);
		if (!hes_xhci_reset(&hc, kPolls)) {
			// The controller could still access this pinned allocation.
			printf("HES USBHOST: shutdown reset failed, retaining DMA memory\n");
			return;
		}
	}
	dma->complete(kIODirectionInOut);
	dma->release();
}

void inspectCore(bool host)
{
	Window core;
	if (!mapWindow(core, HES_DWC3_BASE, HES_DWC3_BYTES, host)) {
		printf("HES USBHOST: DWC3 map failed\n");
		return;
	}
	const uint32_t id = read32(&core, HES_DWC3_GSNPSID);
	const uint32_t gctl = read32(&core, HES_DWC3_GCTL);
	const uint32_t params = read32(&core, HES_DWC3_GHWPARAMS0);
	const uint32_t ver = read32(&core, HES_DWC3_VER_NUMBER);
	const uint32_t usb2 = read32(&core, HES_DWC3_GUSB2PHYCFG0);
	const uint32_t usb3 = read32(&core, HES_DWC3_GUSB3PIPECTL0);
	printf("HES USBHOST: DWC3 GSNPSID=%08x GCTL=%08x GUCTL=%08x GHWPARAMS0=%08x\n",
	       id, gctl, read32(&core, HES_DWC3_GUCTL), params);
	printf("HES USBHOST: VER_NUMBER=%08x GUSB2PHYCFG0=%08x GUSB3PIPECTL0=%08x\n",
	       ver, usb2, usb3);
	hes_xhci hc;
	if (!host) {
		if (probe(core, hc))
			logPorts(hc);
		return;
	}

	struct hes_dwc3_version version;
	uint32_t next;
	if (!hes_dwc3_version(id, ver, &version) || !hes_dwc3_host_gctl(gctl, params, &next) ||
	    ((usb2 | usb3) & HES_PHY_SOFTRESET)) {
		printf("HES USBHOST: DWC3 identity, capability or reset state unsafe\n");
		return;
	}
	// Do not take over a running peripheral, even without a CDC boot argument.
	if ((gctl & HES_GCTL_PRTCAPDIR) != HES_GCTL_HOST && (params & 3u) == 2u) {
		const uint32_t dctl = read32(&core, 0xc704); // DCTL.RunStop / CSftRst
		if (dctl & (3u << 30)) {
			printf("HES USBHOST: refusing host switch while DWC3 device is active\n");
			return;
		}
	}
	if (next != gctl) {
		write32(&core, HES_DWC3_GCTL, next);
		IOSleep(20);
	}
	if ((read32(&core, HES_DWC3_GCTL) & (HES_GCTL_PRTCAPDIR | HES_GCTL_CORESOFTRESET)) !=
	    HES_GCTL_HOST) {
		printf("HES USBHOST: GCTL host switch failed\n");
		return;
	}
	if (probe(core, hc))
		testHost(hc, params >> 24);
}

void waitBits(const Window &w, uint32_t off, uint32_t mask, uint32_t want, unsigned ms)
{
	for (unsigned i = 0; i < ms * 10U; ++i) {
		if ((read32(const_cast<Window *>(&w), off) & mask) == want)
			return;
		IODelay(100);
	}
}

void rmw32(Window &w, uint32_t off, uint32_t mask, uint32_t val)
{
	write32(&w, off, (read32(&w, off) & ~mask) | val);
}

bool enableHostClocks()
{
	if (!mapWindow(gHostGcc, HES_USB_GCC_BASE, 0x60000U, true))
		return false;
	write32(&gHostGcc, HES_GCC_GPLL0_VOTE, read32(&gHostGcc, HES_GCC_GPLL0_VOTE) | 1U);

	rmw32(gHostGcc, HES_GCC_USB3_PHY_GDSC, 1U, 1U << 11);
	waitBits(gHostGcc, HES_GCC_USB3_PHY_GDSC, 0x80000000U, 0x80000000U, 50U);

	rmw32(gHostGcc, HES_GCC_USB30_GDSC, 1U, 1U << 11);
	waitBits(gHostGcc, HES_GCC_USB30_GDSC, 0x80000000U, 0x80000000U, 50U);

	/* Ensure Mock UTMI RCG is on 19.2 MHz XO (src 0). */
	if ((read32(&gHostGcc, HES_GCC_USB30_UTMI_RCG + 4U) & 0x71FU) != 0U) {
		rmw32(gHostGcc, HES_GCC_USB30_UTMI_RCG + 4U, 0x71FU, 0U);
		write32(&gHostGcc, HES_GCC_USB30_UTMI_RCG, read32(&gHostGcc, HES_GCC_USB30_UTMI_RCG) | 1U);
		waitBits(gHostGcc, HES_GCC_USB30_UTMI_RCG, 1U, 0U, 10U);
	}

	constexpr uint32_t kCbcrs[] = {
		HES_GCC_USB30_MASTER_CBCR,
		HES_GCC_USB30_SLEEP_CBCR,
		HES_GCC_USB30_UTMI_CBCR,
		HES_GCC_USB30_CFG_NOC_CBCR,
		HES_GCC_USB30_AGGRE_CBCR,
	};
	for (uint32_t off : kCbcrs) {
		write32(&gHostGcc, off, read32(&gHostGcc, off) | 1U);
		waitBits(gHostGcc, off, 0x80000000U, 0U, 20U);
	}

	Window tcsr;
	if (mapWindow(tcsr, HES_USB_TCSR_CLKREF_BASE, 0x100U, true)) {
		write32(&tcsr, HES_TCSR_USB3_CLKREF, read32(&tcsr, HES_TCSR_USB3_CLKREF) | 1U);
		write32(&tcsr, HES_TCSR_USB2_CLKREF, read32(&tcsr, HES_TCSR_USB2_CLKREF) | 1U);
	}
	const uint32_t gdsc = read32(&gHostGcc, HES_GCC_USB30_GDSC);
	const uint32_t mcb = read32(&gHostGcc, HES_GCC_USB30_MASTER_CBCR);
	const uint32_t ucb = read32(&gHostGcc, HES_GCC_USB30_UTMI_CBCR);
	printf("HES USBHOST: clocks gdsc=%08x master=%08x utmi=%08x\n", gdsc, mcb, ucb);
	return (gdsc & 0x80000001U) == 0x80000000U && !((mcb | ucb) & 0x80000000U);
}

bool setupCoherentSmmu()
{
	HesAppsSmmuGuard owner;
	if (!owner) {
		printf("HES USBHOST: shared SMMU lock unavailable\n");
		return false;
	}
	HesAppsSmmuClaimState existing;
	if (!owner.state(HesAppsSmmuClient::Usb, &existing) || existing != HesAppsSmmuClaimState::Free)
		return false;
	if (!mapWindow(gHostSmmu, HES_USB_SMMU_BASE, HES_USB_SMMU_BYTES, true)) {
		printf("HES USBHOST: SMMU rw map failed\n");
		return false;
	}
	const uint32_t cr0 = read32(&gHostSmmu, 0x00U);
	const uint32_t id0 = read32(&gHostSmmu, 0x20U);
	const uint32_t id1 = read32(&gHostSmmu, 0x24U);
	const uint32_t id2 = read32(&gHostSmmu, 0x28U);
	const uint32_t streams = id0 & 0xffU;
	const uint32_t banks = id1 & 0xffU;
	const uint32_t pages = 2U << ((id1 >> 28) & 7U);
	if (streams == 0U || streams > 128U || banks == 0U || banks > 128U || pages > 128U) {
		printf("HES USBHOST: SMMU bad geometry id0=%08x id1=%08x\n", id0, id1);
		return false;
	}

	static uint32_t smrs[128];
	static uint32_t s2crs[128];
	static uint32_t cbSctlrs[128];
	for (uint32_t i = 0U; i < streams; ++i) {
		smrs[i] = read32(&gHostSmmu, 0x800U + 4U * i);
		s2crs[i] = read32(&gHostSmmu, 0xc00U + 4U * i);
	}
	for (uint32_t b = 0U; b < banks; ++b)
		cbSctlrs[b] = read32(&gHostSmmu, (pages + b) * 4096U);

	struct hes_usb_smmu_plan plan = {};
	hes_apps_smmu_resources held{};
	if (!owner.snapshot(&held) ||
	    !hes_usb_smmu_plan_excluding(cr0, id0, id1, id2, smrs, s2crs, streams,
	                                 cbSctlrs, banks, &held, &plan)) {
		printf("HES USBHOST: SMMU plan failed cr0=%08x id0=%08x id1=%08x id2=%08x\n",
		       cr0, id0, id1, id2);
		return false;
	}

	if (!gSmmuL1Table) {
		const IOOptionBits opts = static_cast<IOOptionBits>(kIODirectionInOut) |
		                          static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous);
		gSmmuL1Table = IOBufferMemoryDescriptor::withOptions(opts, 0x4000U, 0x4000U);
		if (!gSmmuL1Table || gSmmuL1Table->prepare(kIODirectionInOut) != kIOReturnSuccess) {
			printf("HES USBHOST: SMMU L1 table alloc/prepare failed\n");
			OSSafeReleaseNULL(gSmmuL1Table);
			return false;
		}
		auto *tbl = static_cast<uint64_t *>(gSmmuL1Table->getBytesNoCopy());
		memset(tbl, 0, 0x4000U);
		if (!hes_usb_smmu_build_l1_identity(tbl, 64U))
			return false;
#if defined(__aarch64__)
		const uintptr_t base = reinterpret_cast<uintptr_t>(tbl);
		for (uintptr_t a = base; a < base + 4096U; a += 64U)
			__asm__ volatile("dc cvac, %0" :: "r"(a) : "memory");
		__asm__ volatile("dsb sy" ::: "memory");
#endif
	}

	IOByteCount segLen = 0;
	const uint64_t tablePa = gSmmuL1Table->getPhysicalSegment(0, &segLen, kIOMemoryMapperNone);
	if (!tablePa || segLen < 4096U || (tablePa & 0xfffULL) != 0ULL) {
		printf("HES USBHOST: SMMU L1 table PA invalid\n");
		return false;
	}

	const uint32_t cbBase = (plan.pages + plan.bank) * 4096U;
	const uint32_t cbarVal = (1U << 16) | (0xFU << 12) | (3U << 8);
	const uint32_t tcr2Val = plan.oas | (7U << 15);
	const uint32_t tcrVal = 28U | (1U << 8) | (1U << 10) | (3U << 12) | (1U << 23);
	const uint32_t sctlrVal = 1U | (1U << 1) | (1U << 2) | (1U << 5) | (1U << 12);

	hes_apps_smmu_resources claim{};
	claim.streams[plan.slot / 64] = UINT64_C(1) << (plan.slot % 64);
	claim.banks[plan.bank / 64] = UINT64_C(1) << (plan.bank % 64);
	claim.asids[0] = 1; // existing USB context uses ASID zero
	if (!owner.claim(HesAppsSmmuClient::Usb, claim)) return false;
	if (!owner.begin(HesAppsSmmuClient::Usb)) {
		(void)owner.cancel(HesAppsSmmuClient::Usb); return false;
	}
	/* Program disabled context bank; use CB_TLBIASID (0x610) only — NEVER CB_TLBIALL (0x618). */
	write32(&gHostSmmu, cbBase + 0x00U, 0U);
	write32(&gHostSmmu, 0x1800U + 4U * plan.bank, 1U);
	write32(&gHostSmmu, 0x1000U + 4U * plan.bank, cbarVal);
	write32(&gHostSmmu, cbBase + 0x10U, tcr2Val);
	write32(&gHostSmmu, cbBase + 0x30U, tcrVal);
	write32(&gHostSmmu, cbBase + 0x20U, static_cast<uint32_t>(tablePa));
	write32(&gHostSmmu, cbBase + 0x24U, static_cast<uint32_t>(tablePa >> 32));
	write32(&gHostSmmu, cbBase + 0x28U, 0U);
	write32(&gHostSmmu, cbBase + 0x2CU, 0U);
	write32(&gHostSmmu, cbBase + 0x38U, 0xFFU); /* Attr0 = Normal WB-RWA ISH */
	write32(&gHostSmmu, cbBase + 0x3CU, 0U);
	write32(&gHostSmmu, cbBase + 0x610U, 0U);   /* CB_TLBIASID */
	write32(&gHostSmmu, cbBase + 0x7F0U, 0U);   /* CB_TLBSYNC */
	waitBits(gHostSmmu, cbBase + 0x7F4U, 1U, 0U, 10U);
	if (read32(&gHostSmmu, cbBase + 0x7F4U) & 1U) {
		(void)owner.quarantine(HesAppsSmmuClient::Usb); return false;
	}
	write32(&gHostSmmu, cbBase + 0x58U, read32(&gHostSmmu, cbBase + 0x58U));
	write32(&gHostSmmu, cbBase + 0x00U, sctlrVal);
	write32(&gHostSmmu, 0xC00U + 4U * plan.slot, plan.bank);
	write32(&gHostSmmu, 0x800U + 4U * plan.slot, 0x80000000U | HES_USB_SID);

	const uint32_t rbSctlr = read32(&gHostSmmu, cbBase + 0x00U);
	const uint32_t rbS2cr = read32(&gHostSmmu, 0xC00U + 4U * plan.slot);
	const uint32_t rbSmr = read32(&gHostSmmu, 0x800U + 4U * plan.slot);
	const bool ok = rbSctlr == sctlrVal && rbS2cr == plan.bank &&
	    rbSmr == (0x80000000U | HES_USB_SID) &&
	    read32(&gHostSmmu, 0x1800U + 4U * plan.bank) == 1U &&
	    read32(&gHostSmmu, 0x1000U + 4U * plan.bank) == cbarVal &&
	    read32(&gHostSmmu, cbBase + 0x10U) == tcr2Val &&
	    read32(&gHostSmmu, cbBase + 0x30U) == tcrVal &&
	    read32(&gHostSmmu, cbBase + 0x20U) == static_cast<uint32_t>(tablePa) &&
	    read32(&gHostSmmu, cbBase + 0x24U) == static_cast<uint32_t>(tablePa >> 32) &&
	    read32(&gHostSmmu, cbBase + 0x28U) == 0U && read32(&gHostSmmu, cbBase + 0x2CU) == 0U &&
	    read32(&gHostSmmu, cbBase + 0x38U) == 0xFFU && read32(&gHostSmmu, cbBase + 0x3CU) == 0U;
	gSmmuInfo = plan.slot | (plan.bank << 16);
	printf("HES USBHOST: SMMU S1 coherent slot=%u bank=%u reuse=%d ok=%d sctlr=%08x s2cr=%08x smr=%08x\n",
	       plan.slot, plan.bank, plan.reuse_slot ? 1 : 0, ok ? 1 : 0, rbSctlr, rbS2cr, rbSmr);
	if (!ok || !owner.activate(HesAppsSmmuClient::Usb)) {
		(void)owner.quarantine(HesAppsSmmuClient::Usb); return false;
	}
	return true;
}

void setUtmiAsPipe(bool utmi)
{
	const uint32_t want = utmi ? (HES_QS_PIPE_UTMI_CLK_SEL | HES_QS_PIPE3_PHYSTATUS_SW) : 0U;
	const uint32_t mask = HES_QS_PIPE_UTMI_CLK_DIS | HES_QS_PIPE3_PHYSTATUS_SW | HES_QS_PIPE_UTMI_CLK_SEL;
	if ((read32(&gHostQscratch, HES_QS_GEN_CFG) & mask) == want)
		return;
	rmw32(gHostQscratch, HES_QS_GEN_CFG, 0U, HES_QS_PIPE_UTMI_CLK_DIS);
	IODelay(200);
	rmw32(gHostQscratch, HES_QS_GEN_CFG, HES_QS_PIPE_UTMI_CLK_SEL | HES_QS_PIPE3_PHYSTATUS_SW, want);
	IODelay(200);
	rmw32(gHostQscratch, HES_QS_GEN_CFG, HES_QS_PIPE_UTMI_CLK_DIS, 0U);
}

void tuneRepeaterHost()
{
	if (!repeaterArg)
		return;
	if (!baldur_spmi_write8 || !baldur_spmi_read8 || !hes_spmi_channel_info) {
		printf("HES USBHOST: hes-usb-repeater=1 requested but SPMI unavailable\n");
		return;
	}
	uint32_t apid = 0U, owner = 0xFFU;
	if (hes_spmi_channel_info(HES_EUSB2_REPEATER_BUS, HES_EUSB2_REPEATER_PPID, &apid, &owner) != 0 ||
	    owner != 0U) {
		printf("HES USBHOST: PMIH010X non-EE0 or missing (owner=%u); skipping writes\n", owner);
		return;
	}
	hes_usb_reg_pair seq[16];
	const size_t n = hes_usb_repeater_host_seq(seq, 16U);
	for (size_t i = 0; i < n; ++i) {
		const int rc = baldur_spmi_write8(HES_EUSB2_REPEATER_BUS, HES_EUSB2_REPEATER_PPID,
		                                  seq[i].reg, seq[i].val);
		if (rc != 0) {
			printf("HES USBHOST: PMIH010X write reg=0x%02x failed rc=%d\n", seq[i].reg, rc);
			return;
		}
	}
	uint8_t st = 0U;
	for (unsigned i = 0; i < 50U; ++i) {
		IODelay(100);
		if (baldur_spmi_read8(HES_EUSB2_REPEATER_BUS, HES_EUSB2_REPEATER_PPID,
		                      HES_REPEATER_REG_STATUS, &st) == 0 &&
		    (st & HES_REPEATER_STATUS_OK))
			break;
	}
	printf("HES USBHOST: PMIH010X host tune applied status=0x%02x\n", st);
}

void resetAndInitM31Phy()
{
	rmw32(gHostGcc, HES_GCC_QUSB2PHY_BCR, 0U, 1U);
	IODelay(50);
	rmw32(gHostGcc, HES_GCC_QUSB2PHY_BCR, 1U, 0U);
	IODelay(50);

	rmw32(gHostHsPhy, 0x094U, 1U << 1, 1U << 1); /* CFG0: override enable */
	rmw32(gHostHsPhy, 0x050U, 1U << 1, 1U << 1); /* UTMI_CTRL5: POR=1 */
	rmw32(gHostHsPhy, 0x054U, 1U << 0, 1U << 0); /* COMMON0: PHY_ENABLE=1 */
	rmw32(gHostHsPhy, 0x154U, 1U << 0, 0U);      /* CFG1: PLL_EN=0 */
	rmw32(gHostHsPhy, 0x0B8U, 1U << 0, 1U << 0); /* FSEL_SEL=1 */
	rmw32(gHostHsPhy, 0x054U, 7U << 4, 6U << 4); /* FSEL=6 (38.4 MHz) */
	rmw32(gHostHsPhy, 0x16CU, 3U << 2, 0U);      /* HSTX_PE=0 */
	rmw32(gHostHsPhy, 0x17CU, 0xFU, 7U);         /* HSTX_SWING=7 */
	rmw32(gHostHsPhy, 0x168U, 7U, 0U);           /* HSTX_SLEW=0 */
	rmw32(gHostHsPhy, 0x15CU, 3U, 0U);           /* PLL_LOCK_TIME=0 */
	rmw32(gHostHsPhy, 0x064U, 1U << 3, 1U << 3); /* USB2_SUSPEND_N_SEL=1 */
	rmw32(gHostHsPhy, 0x064U, 1U << 2, 1U << 2); /* USB2_SUSPEND_N=1 */
	rmw32(gHostHsPhy, 0x03CU, 1U << 0, 1U << 0); /* UTMI_CTRL0: SLEEPM=1 */
	rmw32(gHostHsPhy, 0x054U, 1U << 1, 1U << 1); /* SIDDQ_SEL=1 */
	rmw32(gHostHsPhy, 0x054U, 1U << 2, 0U);      /* SIDDQ=0 */
	rmw32(gHostHsPhy, 0x050U, 1U << 1, 0U);      /* UTMI_CTRL5: POR=0 */
	rmw32(gHostHsPhy, 0x064U, 1U << 3, 0U);      /* USB2_SUSPEND_N_SEL=0 */
	rmw32(gHostHsPhy, 0x094U, 1U << 1, 0U);      /* CFG0: override disable */
	IOSleep(2);
}

void ucsiOnState(void *, bool up)
{
	if (!gUcsiLock)
		return;
	IOLockLock(gUcsiLock);
	gUcsiLinkUp = up;
	gUcsiLinkDirty = true;
	IOLockUnlock(gUcsiLock);
}

void ucsiOnRx(void *, const uint8_t *data, uint32_t len)
{
	if (!gUcsiLock || !data || len < 12U || len > HES_UCSI_MAX_MSG)
		return;
	IOLockLock(gUcsiLock);
	UcsiRxSlot &slot = gUcsiRx[gUcsiRxHead % 4U];
	if (!slot.used) {
		memcpy(slot.data, data, len);
		slot.len = len;
		slot.used = true;
		++gUcsiRxHead;
	}
	IOLockUnlock(gUcsiLock);
}

void sendUcsiTx(const uint8_t *buf, size_t len)
{
	if (!len || !hes_soccp_usb_send)
		return;
	const int rc = hes_soccp_usb_send(buf, static_cast<uint32_t>(len));
	if (rc != 0)
		printf("HES USBHOST: UCSI TX (%zu B) failed rc=%d\n", len, rc);
}

hes_orientation readOrientation(const Window &gpio)
{
	if (!gpio.words)
		return HES_CC_UNKNOWN;
	return (read32(const_cast<Window *>(&gpio), 4U) & 1U) ? HES_CC2 : HES_CC1;
}

void runHostStack()
{
	if (cdcArg == 1U && hes_usb_cdc_quiesce) {
		printf("HES USBHOST: quiescing early CDC before host switch\n");
		hes_usb_cdc_quiesce();
		IOSleep(20);
	}
	if (!mapWindow(gHostCore, HES_DWC3_BASE, HES_DWC3_BYTES, true) ||
	    !mapWindow(gHostQscratch, HES_USB_QSCRATCH_BASE, HES_USB_QSCRATCH_BYTES, true) ||
	    !mapWindow(gHostHsPhy, HES_EUSB2_BASE, HES_EUSB2_BYTES, true)) {
		printf("HES USBHOST: mode 3 MMIO map failed\n");
		return;
	}
	if (honorSsArg) {
		// Preserve the inherited clock/PHY snapshot for the reference preflight.
		// It must retire device DMA before this driver changes the SMMU.
		if (hes_honor_usb_enter_host() < 0) {
			printf("HES USBHOST: reference USB3 handoff failed; adoption stopped\n");
			return;
		}
	} else if (!enableHostClocks()) {
		printf("HES USBHOST: host clocks unavailable\n");
		return;
	}
	if (!honorSsArg && !setupCoherentSmmu()) {
		printf("HES USBHOST: SMMU Stage-1 setup failed; aborting mode 3\n");
		return;
	}

	const uint32_t id = read32(&gHostCore, HES_DWC3_GSNPSID);
	const uint32_t verRaw = read32(&gHostCore, HES_DWC3_VER_NUMBER);
	const uint32_t params = read32(&gHostCore, HES_DWC3_GHWPARAMS0);
	struct hes_dwc3_version ver = {};
	if (!hes_dwc3_version(id, verRaw, &ver) || (params & 3U) != 2U) {
		printf("HES USBHOST: unexpected DWC3 id=%08x ver=%08x params=%08x\n", id, verRaw, params);
		return;
	}

	if (!honorSsArg) {
	/* Disarm any inherited device-mode state and VBUS override bits. */
	rmw32(gHostCore, HES_DWC3_DCTL, 1U << 31, 0U);
	write32(&gHostCore, HES_DWC3_DEVTEN, 0U);
	write32(&gHostCore, HES_DWC3_GEVNTSIZ0, 0x80000000U);
	const uint32_t evCnt = read32(&gHostCore, HES_DWC3_GEVNTCOUNT0);
	if (evCnt)
		write32(&gHostCore, HES_DWC3_GEVNTCOUNT0, evCnt);
	rmw32(gHostQscratch, HES_QS_HS_PHY_CTRL, HES_QS_HS_VBUS_BITS, 0U);
	rmw32(gHostQscratch, HES_QS_SS_PHY_CTRL, HES_QS_SS_VBUS_BIT, 0U);

	tuneRepeaterHost();
	resetAndInitM31Phy();
	setUtmiAsPipe(true);

	/* Core + USB2 PHY soft-reset for clean host transition. */
	rmw32(gHostCore, HES_DWC3_GCTL, 0U, HES_GCTL_CORESOFTRESET);
	rmw32(gHostCore, HES_DWC3_GUSB2PHYCFG0, 0U, HES_PHY_SOFTRESET);
	IOSleep(50);
	rmw32(gHostCore, HES_DWC3_GUSB2PHYCFG0, HES_PHY_SOFTRESET, 0U);
	IOSleep(50);
	rmw32(gHostCore, HES_DWC3_GCTL, HES_GCTL_CORESOFTRESET, 0U);

	rmw32(gHostCore, HES_DWC3_GUSB2PHYCFG0, HES_USB2_SUSPHY | HES_USB2_ENBLSLPM, 0U);
	rmw32(gHostCore, HES_DWC3_GUSB3PIPECTL0, HES_USB3_SUSPHY | HES_USB3_UX_EXIT_PX, 0U);
	rmw32(gHostCore, HES_DWC3_GCTL, 0U, HES_GCTL_DSBLCLKGTNG);
	write32(&gHostCore, HES_DWC3_GCTL1,
	        hes_dwc3_host_gctl1(read32(&gHostCore, HES_DWC3_GCTL1), &ver));
	rmw32(gHostCore, HES_DWC3_GUCTL, 0U, HES_GUCTL_SPRSCTRLTRANSEN);
	rmw32(gHostCore, HES_DWC3_LLUCTL, 0U, HES_LLUCTL_FORCE_GEN1);
	rmw32(gHostCore, HES_DWC3_GCTL, HES_GCTL_PRTCAPDIR, HES_GCTL_HOST);
	IOSleep(20);

	}
	// The reference has verified a halted controller and retired inherited
	// device DMA before replacing this stream's translation context.
	if (honorSsArg && !setupCoherentSmmu()) {
		printf("HES USBHOST: reference SMMU setup failed; adoption stopped\n");
		return;
	}
	hes_xhci hc = {};
	if (!probe(gHostCore, hc))
		return;
	uint32_t sts = UINT32_MAX;
	for (unsigned t = 0U; t < 200U; ++t) {
		uint32_t cmd = 0U;
		if (hes_xhci_status(&hc, &cmd, &sts) && (sts & (1U << 11)) == 0U)
			break;
		IOSleep(5);
	}
	printf("HES USBHOST: mode 3 xHCI CNR poll STS=%08x op=0x%x ports=%u intrs=%u\n",
	       sts, hc.caps.op, hc.caps.ports, hc.caps.interrupters);
	if (sts == UINT32_MAX || (sts & (1U << 11)) != 0U)
		return;

	if (!hes_usb_apple_start(&hc.caps, gHostCore.words, id, gSmmuInfo)) {
		printf("HES USBHOST: AppleUSBXHCI adoption/start failed\n");
		return;
	}

	Window gpio;
	(void)mapWindow(gpio, 0x0F100000ULL + HES_USB_PORTSELECT_GPIO * 0x1000ULL, 8U);

	bool ucsiActive = false;
	if (ucsiArg && hes_soccp_usb_register && hes_soccp_usb_send) {
		gUcsiLock = IOLockAlloc();
		if (gUcsiLock && hes_soccp_usb_register(HES_UCSI_OWNER, &ucsiOnState, &ucsiOnRx, nullptr) == 0) {
			ucsiActive = true;
			printf("HES USBHOST: UCSI registered on shared SOCCP GLINK\n");
		}
	}

	uint8_t txBuf[HES_UCSI_MAX_MSG];
	uint8_t rxBuf[HES_UCSI_MAX_MSG];
	HesUsbHostTree lastTree = {};
	uint32_t lastP1 = 0U, lastP2 = 0U, lastUcsiState = UINT32_MAX, lastUcsiRaw = 0U;
	uint32_t lastTcPhase = UINT32_MAX;
	unsigned tick = 0U;
	for (;;) {
		if (ucsiActive) {
			bool dirty = false, up = false;
			IOLockLock(gUcsiLock);
			if (gUcsiLinkDirty) {
				dirty = true;
				up = gUcsiLinkUp;
				gUcsiLinkDirty = false;
			}
			IOLockUnlock(gUcsiLock);
			if (dirty) {
				printf("HES USBHOST: SOCCP link up=%d\n", up ? 1 : 0);
				if (up) {
					const size_t n = hes_ucsi_init(&gUcsi, txBuf, sizeof(txBuf));
					sendUcsiTx(txBuf, n);
				} else {
					memset(&gUcsi, 0, sizeof(gUcsi));
				}
			}
			for (;;) {
				uint32_t rlen = 0U;
				IOLockLock(gUcsiLock);
				UcsiRxSlot &slot = gUcsiRx[gUcsiRxTail % 4U];
				if (slot.used) {
					rlen = slot.len;
					memcpy(rxBuf, slot.data, rlen);
					slot.used = false;
					++gUcsiRxTail;
				}
				IOLockUnlock(gUcsiLock);
				if (!rlen)
					break;
				const size_t n = hes_ucsi_on_rx(&gUcsi, rxBuf, rlen, txBuf, sizeof(txBuf));
				sendUcsiTx(txBuf, n);
			}
			const size_t tn = hes_ucsi_on_tick(&gUcsi, txBuf, sizeof(txBuf));
			sendUcsiTx(txBuf, tn);
		}

		const bool fastUcsi = ucsiActive && hes_ucsi_needs_fast_poll(&gUcsi);
		if (!fastUcsi || (tick % 25U) == 0U) {
			HesUsbHostTree tree = {};
			uint32_t cmd = 0U, curSts = 0U, p1 = 0U, p2 = 0U;
			hes_usb_apple_poll_tree(&tree, &cmd, &curSts, &p1, &p2);

			bool bmValid = false, bmOnline = false;
			uint32_t bmMv = 0U, bmMa = 0U;
			if (hes_power_usb_vbus_sample)
				bmValid = hes_power_usb_vbus_sample(&bmOnline, &bmMv, &bmMa);
			const hes_ucsi_status *us = gUcsi.conns[1].valid ? &gUcsi.conns[1].decoded : nullptr;
			const hes_vbus vbus = hes_usb_derive_vbus(us, bmValid, bmOnline, bmMv);
			const hes_orientation orient = readOrientation(gpio);
			if (us) {
				hes_typec_sample sample = {};
				sample.status = *us;
				sample.orientation = orient;
				sample.vbus = vbus;
				sample.fresh = gUcsi.ready;
				sample.fault = (gUcsi.state == HES_UCSI_FAILED);
				sample.source_authorized = false; /* ADSP/SoCCP owns VBUS sourcing */
				sample.stopped = (gTypec.phase == HES_TC_IDLE || gTypec.phase == HES_TC_QUIESCE);
				(void)hes_typec_step(&gTypec, &sample);
			}
			const uint32_t uraw = gUcsi.conns[1].valid ? gUcsi.conns[1].raw_status : 0U;
			hes_usb_apple_set_typec_props(static_cast<uint32_t>(gUcsi.state), uraw,
			                              static_cast<uint32_t>(gTypec.phase),
			                              static_cast<uint32_t>(vbus),
			                              static_cast<uint32_t>(orient));

			if (((p1 | p2) & HES_PORT_CCS) != 0U && ((lastP1 | lastP2) & HES_PORT_CCS) == 0U)
				hes_usb_apple_kick_poll();

			const bool changed = (p1 != lastP1) || (p2 != lastP2) ||
			                     (memcmp(&tree, &lastTree, sizeof(tree)) != 0) ||
			                     (static_cast<uint32_t>(gUcsi.state) != lastUcsiState) ||
			                     (uraw != lastUcsiRaw) ||
			                     (static_cast<uint32_t>(gTypec.phase) != lastTcPhase);
			if (changed || (tick % 60U) == 0U) {
				printf("HES USBHOST: cmd=%08x sts=%08x p1=%08x p2=%08x "
				       "ports=%u hubs=%u devs=%u if=%u hid=%u "
				       "ucsi=%u/%08x tc=%u vbus=%u cc=%u bm=%d/%d/%umV\n",
				       cmd, curSts, p1, p2, tree.ports, tree.hubs, tree.devices,
				       tree.interfaces, tree.hid,
				       static_cast<unsigned>(gUcsi.state), uraw,
				       static_cast<unsigned>(gTypec.phase),
				       static_cast<unsigned>(vbus), static_cast<unsigned>(orient),
				       bmValid ? 1 : 0, bmOnline ? 1 : 0, bmMv);
				lastTree = tree;
				lastP1 = p1;
				lastP2 = p2;
				lastUcsiState = static_cast<uint32_t>(gUcsi.state);
				lastUcsiRaw = uraw;
				lastTcPhase = static_cast<uint32_t>(gTypec.phase);
			}
		}
		++tick;
		const bool dark = hes_panel_dark_get && hes_panel_dark_get();
		IOSleep(fastUcsi ? 20U : (dark ? 5000U : 500U));
	}
}

void worker(void *, wait_result_t)
{
	for (unsigned i = 0; i < 200 && !hes_display_first_flip_seen(); ++i)
		IOSleep(50);
	if (mode == 3) {
		runHostStack();
	} else if (mode == 2 && hes_usb_cdc_ready && hes_usb_cdc_ready()) {
		printf("HES USBHOST: refusing host switch, CDC is active\n");
	} else if (!powered()) {
		printf("HES USBHOST: USB power/core clock unavailable\n");
	} else {
		inspectCore(mode == 2);
		if (mode == 1) {
			phyCensus();
			(void)smmuDmaMask();
		}
	}
	thread_terminate(current_thread());
}
} // namespace

extern "C" void baldur_usb_dp_start(void)
{
	if (__atomic_exchange_n(&started, 1u, __ATOMIC_ACQ_REL))
		return;
	(void)PE_parse_boot_argn("hes-usb-host", &mode, sizeof(mode));
	(void)PE_parse_boot_argn("hes-usb-cdc", &cdcArg, sizeof(cdcArg));
	(void)PE_parse_boot_argn("hes-usb-ss", &honorSsArg, sizeof(honorSsArg));
	(void)PE_parse_boot_argn("hes-usb-ucsi", &ucsiArg, sizeof(ucsiArg));
	(void)PE_parse_boot_argn("hes-usb-repeater", &repeaterArg, sizeof(repeaterArg));
	if (!mode)
		return;
	if (mode > 3) {
		printf("HES USBHOST: unsupported hes-usb-host=%u\n", mode);
		return;
	}
	if (!hes_usb_host_mode_allowed(mode, cdcArg)) {
		printf("HES USBHOST: refusing hes-usb-host=%u with hes-usb-cdc=%u\n", mode, cdcArg);
		return;
	}
	thread_t thread = THREAD_NULL;
	if (kernel_thread_start(&worker, nullptr, &thread) == KERN_SUCCESS)
		thread_deallocate(thread);
	else
		printf("HES USBHOST: worker start failed\n");
}
