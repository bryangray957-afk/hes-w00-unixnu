// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <stdint.h>

#include "HesUsbHostXhci.h"

extern "C" {
bool hes_display_first_flip_seen(void);
int hes_usb_cdc_ready(void) __attribute__((weak_import));
void baldur_usb_dp_start(void);
}

namespace {
uint32_t started, mode;
constexpr uint32_t kPolls = 1000;
constexpr uint32_t kPortLimit = 16;

struct Window {
	IOMemoryMap *map = nullptr;
	volatile uint32_t *words = nullptr;
	uint32_t bytes = 0;
	bool writable = false;

	~Window() { OSSafeReleaseNULL(map); }
};

bool mapWindow(Window &w, uint64_t pa, uint32_t bytes, bool writable = false)
{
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
}

// Inspect the inherited V500 mapping only. Never claim a stream or change
// another driver's translation state. Zero means no proven physical DMA.
uint64_t smmuDmaMask()
{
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

void worker(void *, wait_result_t)
{
	for (unsigned i = 0; i < 200 && !hes_display_first_flip_seen(); ++i)
		IOSleep(50);
	if (mode == 2 && hes_usb_cdc_ready && hes_usb_cdc_ready()) {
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
	uint32_t cdc = 0;
	(void)PE_parse_boot_argn("hes-usb-host", &mode, sizeof(mode));
	(void)PE_parse_boot_argn("hes-usb-cdc", &cdc, sizeof(cdc));
	if (!mode)
		return;
	if (!hes_usb_host_mode_allowed(mode, cdc)) {
		printf("HES USBHOST: refusing hes-usb-host=%u with hes-usb-cdc=%u\n", mode, cdc);
		return;
	}
	if (mode > 2) {
		printf("HES USBHOST: unsupported hes-usb-host=%u\n", mode);
		return;
	}
	thread_t thread = THREAD_NULL;
	if (kernel_thread_start(&worker, nullptr, &thread) == KERN_SUCCESS)
		thread_deallocate(thread);
	else
		printf("HES USBHOST: worker start failed\n");
}
