// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <mach/mach_time.h>
#include <stdint.h>
#include <string.h>
#include <sys/errno.h>

#define HES_WCN_STAGE_IMPL 1
#include "HesWcn7850BtUart.h"
#include "HesWcn7850Stage.h"
#include "HesWcn7850StageProto.h"

extern "C" {
int baldur_addon_fw_get_cached(const char *name, const uint8_t **out_data,
                               uint32_t *out_len) __attribute__((weak_import));
void baldur_ethernet_wifi_link(bool up) __attribute__((weak_import));
void baldur_ethernet_wifi_speed(uint64_t bps) __attribute__((weak_import));
}

namespace {

constexpr uint32_t kGeniSeStatus = 0x40U;
constexpr uint32_t kGeniMClkCfg = 0x48U;
constexpr uint32_t kGeniSClkCfg = 0x4CU;
constexpr uint32_t kGeniTxFifoStatus = 0x800U;
constexpr uint32_t kGeniRxFifoStatus = 0x804U;
constexpr uint32_t kGeniActiveMask = 1U | (1U << 12);
constexpr uint32_t kGeniFifoCountMask = 0x0FFFFFFFU;

struct StageContext {
	hes_wcn_stage_owner owner;
	hes_wcn_stage_grant grant;
	hes_wcn_wifi_stage stage;
	hes_wcn_bt_stage bt;
	IOBufferMemoryDescriptor *arena;
	IOBufferMemoryDescriptor *tables;
	hes_wcn_smmu_map mapping;
	uint8_t mac[6];
	uint64_t se5RootHz;
	bool ownerBound;
	bool wifiBound;
	bool btBound;
	bool claimed;
	bool quarantined;
	bool wifiReady;
	bool btReady;
	bool linkUp;
};

StageContext gCtx;
uint32_t gBusy;
void dmaFence();

bool fetchCachedBlob(const char *name, const char *fallback,
                     const uint8_t **outData, uint32_t *outLen)
{
	*outData = nullptr;
	*outLen = 0;
	if (!baldur_addon_fw_get_cached)
		return false;
	if (baldur_addon_fw_get_cached(name, outData, outLen) == 0 && *outData && *outLen)
		return true;
	if (fallback && baldur_addon_fw_get_cached(fallback, outData, outLen) == 0 &&
	    *outData && *outLen)
		return true;
	*outData = nullptr;
	*outLen = 0;
	return false;
}

size_t pageRoundUp(size_t n)
{
	const size_t mask = HES_WCN_DMA_PAGE - 1U;
	return (n + mask) & ~mask;
}

void releaseBuffer(IOBufferMemoryDescriptor *&desc)
{
	if (desc) {
		desc->complete();
		desc->release();
		desc = nullptr;
	}
}

bool allocDmaBuffer(IOBufferMemoryDescriptor *&out, size_t bytes, uint64_t *physOut)
{
	releaseBuffer(out);
	const size_t aligned = pageRoundUp(bytes);
	if (!aligned || aligned > HES_WCN_POOL_SIZE)
		return false;
	const IOOptionBits options =
	    static_cast<IOOptionBits>(kIODirectionInOut) |
	    static_cast<IOOptionBits>(kIOMemoryMapperNone) |
	    static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous) |
	    static_cast<IOOptionBits>(kIOMapWriteCombineCache);
	/* ARM64 Outer Shareable Normal NC (patched XNU WCOMB), used for both
	 * arena data and separate immutable SMMU tables. The 44-byte MHI contexts have
	 * unaligned fields and share cache lines between host and device writers.
	 * Per-context cache-line clean/invalidate can overwrite device progress.
	 * The owner must map the same NC attributes and create no cached alias. */
	IOBufferMemoryDescriptor *desc = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
	    kernel_task, options, aligned, 0x0000000FFFFFF000ULL);
	if (!desc || desc->prepare() != kIOReturnSuccess) {
		OSSafeReleaseNULL(desc);
		return false;
	}
	uint8_t *ptr = static_cast<uint8_t *>(desc->getBytesNoCopy());
	if (!ptr || (reinterpret_cast<uintptr_t>(ptr) & (HES_WCN_DMA_PAGE - 1U))) {
		desc->complete();
		desc->release();
		return false;
	}
	memset(ptr, 0, aligned);
	IOByteCount segLen = 0;
	const uint64_t phys = desc->getPhysicalSegment(0, &segLen, kIOMemoryMapperNone);
	if (!phys || segLen < aligned || (phys & (HES_WCN_DMA_PAGE - 1U))) {
		desc->complete();
		desc->release();
		return false;
	}
	out = desc;
	if (physOut)
		*physOut = phys;
	return true;
}

void resetWifiStageLocked()
{
	if (gCtx.claimed || gCtx.quarantined)
		return; /* An unsuccessful teardown must retain every DMA reference. */
	if (!hes_wcn_qmi_fresh(&gCtx.stage.runtime.qmi)) {
		/* Never memset away retained grants or an in-flight QMI handshake.
		 * Only an explicit quiesced retire may return the QMI object to
		 * UNINIT; otherwise retain the arena/tables and quarantine Stage. */
		gCtx.quarantined = true;
		return;
	}
	releaseBuffer(gCtx.tables);
	releaseBuffer(gCtx.arena);
	memset(&gCtx.mapping, 0, sizeof(gCtx.mapping));
	memset(&gCtx.stage, 0, sizeof(gCtx.stage));
	memset(&gCtx.grant, 0, sizeof(gCtx.grant));
	gCtx.claimed = false;
	gCtx.wifiReady = false;
	gCtx.linkUp = false;
}

bool stageClaim(void *ctx)
{
	auto *sc = static_cast<StageContext *>(ctx);
	if (!sc || !sc->ownerBound || !sc->owner.reserve || sc->claimed)
		return false;
	if (!sc->arena || !sc->tables || sc->quarantined)
		return false;
	IOByteCount segLen = 0;
	const uint64_t phys = sc->arena->getPhysicalSegment(0, &segLen, kIOMemoryMapperNone);
	if (!phys || segLen < sc->arena->getLength())
		return false;
	IOByteCount tableLen = 0;
	const uint64_t tablePhys = sc->tables->getPhysicalSegment(0, &tableLen, kIOMemoryMapperNone);
	if (tablePhys != sc->mapping.ttbr0 || tableLen < sc->mapping.table_bytes ||
	    sc->mapping.phys != phys || sc->mapping.bytes != sc->arena->getLength() ||
	    sc->mapping.iova != sc->stage.dma_layout.base ||
	    sc->mapping.msi_phys != sc->owner.msi_target ||
	    sc->mapping.msi_phys != HES_WCN_MSI_TARGET ||
	    sc->mapping.msi_iova != HES_WCN_MSI_IOVA)
		return false;
	const hes_wcn_image arenaImg = {
		static_cast<const uint8_t *>(sc->arena->getBytesNoCopy()),
		static_cast<size_t>(sc->arena->getLength()),
		phys,
	};
	hes_wcn_stage_grant grant = {};
	dmaFence(); /* Publish both immutable tables and arena before any owner access. */
	if (!sc->owner.reserve(sc->owner.ctx, &arenaImg, &sc->mapping, &sc->stage, &grant))
		return false;
	sc->claimed = true;
	hes_wcn_stage1 validated = {};
	if (grant.reservation.context.ttbr0 != sc->mapping.ttbr0 ||
	    !hes_wcn_stage_plan(&grant.reservation, &validated)) {
		if (sc->owner.shutdown(sc->owner.ctx))
			sc->claimed = false;
		else
			sc->quarantined = true;
		return false;
	}
	sc->grant = grant;
	sc->stage.translation = validated;
	sc->stage.client.node = grant.node;
	sc->stage.client.port = grant.port;
	sc->stage.client.instance = grant.instance;
	sc->stage.client.file_id = grant.file_id;
	return true;
}

void dmaFence()
{
#if defined(__aarch64__)
	/* Drain Normal NC stores before MMIO publication and order completed
	 * DMA reads before subsequent descriptor/payload loads. */
	__asm__ volatile("dsb sy" ::: "memory");
#else
	/* Host substitutes only; this is not evidence of ARM DMA ordering. */
	__atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

bool stageDoorbell(void *ctx, hes_wcn_ring_id id, uint64_t wp)
{
	auto *sc = static_cast<StageContext *>(ctx);
	if (!sc || !sc->claimed || sc->quarantined)
		return false;
	dmaFence();
	return sc->owner.doorbell(sc->owner.ctx, id, wp);
}

bool stageProducer(void *ctx, hes_wcn_ring_id id, uint64_t *next)
{
	auto *sc = static_cast<StageContext *>(ctx);
	if (!sc || !sc->claimed || sc->quarantined || !next ||
	    !sc->owner.producer(sc->owner.ctx, id, next))
		return false;
	dmaFence();
	return true;
}

uint64_t stageNow(void *)
{
	uint64_t ns = 0;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / 1000000U;
}

void stageSleep(void *, unsigned ms)
{
	IOSleep(ms);
}

size_t stageBoot(void *ctx, const hes_wcn_fw_plan *plan, hes_wcn_runtime *rt)
{
	auto *sc = static_cast<StageContext *>(ctx);
	if (!sc || !sc->claimed || sc->quarantined || !plan || rt != &sc->stage.runtime)
		return 0;
	const hes_wcn_transport_io io = {sc, stageDoorbell, stageProducer, stageNow, stageSleep};
	if (!hes_wcn_transport_init(&sc->stage.transport, rt, &sc->stage.dma_layout,
	        static_cast<uint8_t *>(sc->arena->getBytesNoCopy()), sc->arena->getLength(), &io))
		return 0;
	dmaFence();
	if (!sc->owner.launch(sc->owner.ctx, plan))
		return 0;
	uint32_t mhiStatus = 0;
	if (!sc->owner.transition(sc->owner.ctx, HES_MHI_READY, &mhiStatus) ||
	    !hes_wcn_fw_transition(rt, mhiStatus))
		return 0;
	if (!sc->owner.transition(sc->owner.ctx, HES_MHI_M0, &mhiStatus) ||
	    !hes_wcn_fw_transition(rt, mhiStatus))
		return 0;
	return hes_wcn_transport_open(&sc->stage.transport, &sc->stage.client);
}

void stageFinish(void *ctx, bool attached)
{
	auto *sc = static_cast<StageContext *>(ctx);
	if (!sc)
		return;
	if (!attached) {
		bool quiesced = false;
		if (sc->claimed) {
			if (!sc->owner.shutdown(sc->owner.ctx)) {
				sc->quarantined = true;
				printf("HES WIFI: teardown unconfirmed; retaining pinned DMA arena\n");
			} else {
				sc->claimed = false;
				quiesced = true;
			}
		} else {
			sc->claimed = false;
		}
		if (quiesced &&
		    !hes_wcn_qmi_retire_memory(&sc->stage.runtime.qmi, true)) {
			sc->quarantined = true;
			printf("HES WIFI: QMI retirement failed; retaining pinned DMA arena\n");
		}
		if (baldur_ethernet_wifi_link)
			baldur_ethernet_wifi_link(false);
		sc->linkUp = false;
		return;
	}
	if (baldur_ethernet_wifi_speed)
		baldur_ethernet_wifi_speed(1000000000ULL);
	if (baldur_ethernet_wifi_link)
		baldur_ethernet_wifi_link(false);
}

size_t stageIpcrExchange(void *ctx, hes_wcn_runtime *rt, size_t txBytes)
{
	auto *sc = static_cast<StageContext *>(ctx);
	if (!sc || !sc->claimed || sc->quarantined || rt != &sc->stage.runtime || !txBytes ||
	    txBytes > sc->stage.ipcr.tx_cap || !sc->stage.ipcr.rx)
		return 0;
	return hes_wcn_transport_exchange(&sc->stage.transport, txBytes);
}

size_t stageIpcrReceive(void *ctx, hes_wcn_runtime *rt)
{
	auto *sc = static_cast<StageContext *>(ctx);
	if (!sc || !sc->claimed || sc->quarantined || rt != &sc->stage.runtime || !sc->stage.ipcr.rx)
		return 0;
	return hes_wcn_transport_receive(&sc->stage.transport);
}

int stageKernelRequest(unsigned long cmd, void *req, void *data, uint32_t len)
{
	hes_wcn_ioctl_reply reply = {};
	const int rc = hes_wcn_apple80211(cmd, req, HES_WCN_REQ_BYTES, len, gCtx.mac, &reply);
	if (rc != 0)
		return rc;
	uint8_t *reqBytes = static_cast<uint8_t *>(req);
	memcpy(reqBytes + 20, &reply.value, 4);
	memcpy(reqBytes + 24, &reply.length, 4);
	if (data && reply.length) {
		if (reply.length > len)
			return EINVAL;
		memcpy(data, reply.data, reply.length);
	}
	return 0;
}

int stageRequest(unsigned long cmd, void *req)
{
	return stageKernelRequest(cmd, req, nullptr, 0);
}

bool setUartRate(const hes_wcn_bt_io *io, uint32_t baud)
{
	if (!io || !io->read || !io->write || !gCtx.se5RootHz)
		return false;
	uint32_t cfg = 0;
	if (!hes_wcn_uart_divider(gCtx.se5RootHz, baud, &cfg))
		return false;
	uint32_t status = 0, txFifo = 0, rxFifo = 0, seClk = 0;
	if (!io->read(io->ctx, HES_WCN_GCC_SE5, &seClk) || (seClk & (1U << 31)))
		return false;
	if (!io->read(io->ctx, HES_WCN_BT_UART_BASE + kGeniSeStatus, &status) ||
	    !io->read(io->ctx, HES_WCN_BT_UART_BASE + kGeniTxFifoStatus, &txFifo) ||
	    !io->read(io->ctx, HES_WCN_BT_UART_BASE + kGeniRxFifoStatus, &rxFifo))
		return false;
	if ((status & kGeniActiveMask) ||
	    (txFifo & kGeniFifoCountMask) ||
	    (rxFifo & kGeniFifoCountMask))
		return false;
	if (!io->write(io->ctx, HES_WCN_BT_UART_BASE + kGeniMClkCfg, cfg) ||
	    !io->write(io->ctx, HES_WCN_BT_UART_BASE + kGeniSClkCfg, cfg))
		return false;
	uint32_t mRead = 0, sRead = 0;
	return io->read(io->ctx, HES_WCN_BT_UART_BASE + kGeniMClkCfg, &mRead) &&
	       io->read(io->ctx, HES_WCN_BT_UART_BASE + kGeniSClkCfg, &sRead) &&
	       mRead == cfg && sRead == cfg;
}

}  // namespace

extern "C" bool hes_wcn_stage_bind(const struct hes_wcn_stage_owner *owner)
{
	if (!owner ||
	    (owner->msi_target && owner->msi_target != HES_WCN_MSI_TARGET))
		return false;
	const bool wifi = owner->reserve && owner->launch && owner->transition &&
	                  owner->doorbell && owner->producer && owner->shutdown;
	const bool anyWifi = owner->reserve || owner->launch || owner->transition ||
	                     owner->doorbell || owner->producer || owner->shutdown;
	uint32_t initialCfg = 0, downloadCfg = 0;
	const bool bt = owner->bt_uart_stop && owner->bt_uart_restart &&
	                hes_wcn_uart_divider(owner->se5_root_hz, HES_BT_BAUD_INITIAL, &initialCfg) &&
	                hes_wcn_uart_divider(owner->se5_root_hz, HES_BT_BAUD_DOWNLOAD, &downloadCfg);
	/* BT-only providers need no DMA callbacks. A partial Wi-Fi handoff is
	 * still a configuration error, never silently downgraded to BT-only. */
	if ((!wifi && !bt) || (anyWifi && !wifi))
		return false;
	if (__atomic_exchange_n(&gBusy, 1U, __ATOMIC_ACQ_REL))
		return false;
	if (gCtx.ownerBound) {
		__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
		return false; /* Never replace an owner under a live DMA grant or UART. */
	}
	gCtx.owner = *owner;
	gCtx.se5RootHz = owner->se5_root_hz;
	gCtx.wifiBound = wifi;
	gCtx.btBound = bt;
	gCtx.ownerBound = true;
	__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
	return true;
}

extern "C" struct hes_wcn_wifi_stage *hes_wcn_staged_kiwi_v2(void)
{
	if (__atomic_exchange_n(&gBusy, 1U, __ATOMIC_ACQ_REL))
		return nullptr;
	if (!gCtx.ownerBound || !gCtx.wifiBound ||
	    gCtx.owner.msi_target != HES_WCN_MSI_TARGET) {
		__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
		return nullptr;
	}
	if (gCtx.claimed || gCtx.quarantined || gCtx.wifiReady) {
		auto *ready = !gCtx.claimed && !gCtx.quarantined && gCtx.wifiReady ? &gCtx.stage : nullptr;
		__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
		return ready;
	}

	const uint8_t *amss = nullptr, *m3 = nullptr, *bdf = nullptr;
	uint32_t amssLen = 0, m3Len = 0, bdfLen = 0;
	if (!fetchCachedBlob("amss.bin", nullptr, &amss, &amssLen) ||
	    !fetchCachedBlob("m3.bin", nullptr, &m3, &m3Len) ||
	    !fetchCachedBlob("bdwlan.elf", "board-2.bin", &bdf, &bdfLen) ||
	    !hes_wcn_stage_blob(HES_WCN_AMSS, amss, amssLen) ||
	    !hes_wcn_stage_blob(HES_WCN_M3, m3, m3Len) ||
	    !hes_wcn_stage_blob(HES_WCN_BDF, bdf, bdfLen)) {
		resetWifiStageLocked();
		__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
		return nullptr;
	}

	const uint64_t iovaBase = HES_WCN_IOVA_BASE + HES_WCN_MSI_SIZE;
	hes_wcn_dma_layout layout = {};
	if (!hes_wcn_dma_plan(amssLen, m3Len, iovaBase, &layout)) {
		resetWifiStageLocked();
		__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
		return nullptr;
	}

	uint64_t arenaPhys = 0;
	if (!allocDmaBuffer(gCtx.arena, layout.bytes, &arenaPhys)) {
		resetWifiStageLocked();
		__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
		return nullptr;
	}
	uint8_t *base = static_cast<uint8_t *>(gCtx.arena->getBytesNoCopy());
	memcpy(base, amss, amssLen);
	memcpy(base + layout.region[HES_DMA_M3].offset, m3, m3Len);

	// Use reserved aperture offset past MSI page; owner maps arena at this IOVA.
	memset(&gCtx.stage, 0, sizeof(gCtx.stage));
	gCtx.stage.dma_layout = layout;
	memcpy(gCtx.stage.rings, layout.rings, sizeof(layout.rings));
	gCtx.stage.images.amss = {base, amssLen, iovaBase};
	gCtx.stage.images.m3 = {base + layout.region[HES_DMA_M3].offset, m3Len,
	                       iovaBase + layout.region[HES_DMA_M3].offset};
	gCtx.stage.images.vectors = base + layout.region[HES_DMA_VECTORS].offset;
	gCtx.stage.images.vector_cap = layout.region[HES_DMA_VECTORS].bytes;
	gCtx.stage.images.vector_dma = iovaBase + layout.region[HES_DMA_VECTORS].offset;
	gCtx.stage.images.sequence = 1U;

	hes_wcn_fw_plan plan = {};
	if (!hes_wcn_stage_prepare(&gCtx.stage.images, bdf, bdfLen, &plan)) {
		resetWifiStageLocked();
		__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
		return nullptr;
	}
	const size_t tableBytes = hes_wcn_smmu_table_bytes(iovaBase, layout.bytes, true);
	uint64_t tablePhys = 0;
	if (!tableBytes || !allocDmaBuffer(gCtx.tables, tableBytes, &tablePhys) ||
	    !hes_wcn_smmu_tables_build(static_cast<uint8_t *>(gCtx.tables->getBytesNoCopy()),
	        gCtx.tables->getLength(), tablePhys, iovaBase, arenaPhys, layout.bytes,
	        gCtx.owner.msi_target, &gCtx.mapping)) {
		resetWifiStageLocked();
		__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
		return nullptr;
	}

	gCtx.stage.client.bdf = bdf;
	gCtx.stage.client.bdf_size = bdfLen;
	gCtx.stage.client.m3_dma = gCtx.stage.images.m3.dma;
	gCtx.stage.client.m3_size = gCtx.stage.images.m3.size;

	gCtx.stage.ipcr.ctx = &gCtx;
	gCtx.stage.ipcr.tx = base + layout.region[HES_DMA_TX_BUFFER].offset;
	gCtx.stage.ipcr.tx_cap = layout.region[HES_DMA_TX_BUFFER].bytes;
	gCtx.stage.ipcr.rx = base + layout.region[HES_DMA_RX_BUFFER].offset;
	gCtx.stage.ipcr.rx_cap = layout.region[HES_DMA_RX_BUFFER].bytes;
	gCtx.stage.ipcr.exchange = stageIpcrExchange;
	gCtx.stage.ipcr.receive = stageIpcrReceive;

	gCtx.stage.claim = stageClaim;
	gCtx.stage.boot = stageBoot;
	gCtx.stage.finish = stageFinish;
	// WMI/HTT is not implemented. Control-plane completion cannot attach en0.
	gCtx.stage.output = nullptr;
	gCtx.stage.request = stageRequest;
	gCtx.stage.kernel_request = stageKernelRequest;
	gCtx.wifiReady = true;

	__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
	return &gCtx.stage;
}

extern "C" const struct hes_wcn_bt_stage *hes_wcn_staged_hmtbtfw20(void)
{
	if (__atomic_exchange_n(&gBusy, 1U, __ATOMIC_ACQ_REL))
		return nullptr;
	if (!gCtx.ownerBound || !gCtx.btBound) {
		__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
		return nullptr;
	}
	if (gCtx.btReady) {
		__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
		return &gCtx.bt; /* Never rewrite a handoff already in use. */
	}
	const uint8_t *btData = nullptr, *nvmData = nullptr;
	uint32_t btLen = 0, nvmLen = 0;
	if (!gCtx.owner.bt_uart_stop || !gCtx.owner.bt_uart_restart ||
	    !fetchCachedBlob("hmtbtfw20.tlv", nullptr, &btData, &btLen) ||
	    !hes_wcn_stage_blob(HES_WCN_BT_PATCH, btData, btLen) ||
	    !fetchCachedBlob("hmtnv20.bin", nullptr, &nvmData, &nvmLen) ||
	    !hes_wcn_stage_blob(HES_WCN_BT_NVM, nvmData, nvmLen)) {
		memset(&gCtx.bt, 0, sizeof(gCtx.bt));
		gCtx.btReady = false;
		__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
		return nullptr;
	}
	gCtx.bt.file = btData;
	gCtx.bt.size = btLen;
	gCtx.bt.set_rate = setUartRate;
	gCtx.bt.nvm = nvmData;
	gCtx.bt.nvm_size = nvmLen;
	gCtx.bt.lifecycle.ctx = gCtx.owner.ctx;
	gCtx.bt.lifecycle.stop = gCtx.owner.bt_uart_stop;
	gCtx.bt.lifecycle.restart = gCtx.owner.bt_uart_restart;
	gCtx.btReady = true;
	__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
	return &gCtx.bt;
}
