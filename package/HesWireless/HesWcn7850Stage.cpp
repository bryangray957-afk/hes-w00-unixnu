// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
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
	IOBufferMemoryDescriptor *ipcrTx;
	IOBufferMemoryDescriptor *ipcrRx;
	IOBufferMemoryDescriptor *eventBuf;
	uint8_t mac[6];
	uint64_t se5RootHz;
	bool ownerBound;
	bool claimed;
	bool wifiReady;
	bool btReady;
	bool linkUp;
};

StageContext gCtx;
uint32_t gBusy;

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
	    static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous);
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
	releaseBuffer(gCtx.arena);
	releaseBuffer(gCtx.ipcrTx);
	releaseBuffer(gCtx.ipcrRx);
	releaseBuffer(gCtx.eventBuf);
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
	if (!sc->arena)
		return false;
	IOByteCount segLen = 0;
	const uint64_t phys = sc->arena->getPhysicalSegment(0, &segLen, kIOMemoryMapperNone);
	const hes_wcn_image arenaImg = {
		static_cast<const uint8_t *>(sc->arena->getBytesNoCopy()),
		static_cast<size_t>(sc->arena->getLength()),
		phys,
	};
	hes_wcn_stage_grant grant = {};
	if (!sc->owner.reserve(sc->owner.ctx, &arenaImg, &sc->stage, &grant))
		return false;
	hes_wcn_stage1 validated = {};
	if (!hes_wcn_stage_plan(&grant.reservation, &validated)) {
		if (sc->owner.shutdown)
			(void)sc->owner.shutdown(sc->owner.ctx);
		return false;
	}
	sc->grant = grant;
	sc->stage.translation = validated;
	sc->stage.client.node = grant.node;
	sc->stage.client.port = grant.port;
	sc->stage.client.instance = grant.instance;
	sc->stage.client.file_id = grant.file_id;
	sc->claimed = true;
	return true;
}

size_t stageBoot(void *ctx, const hes_wcn_fw_plan *plan, hes_wcn_runtime *rt)
{
	auto *sc = static_cast<StageContext *>(ctx);
	if (!sc || !sc->claimed || !plan || !rt || !sc->owner.launch || !sc->owner.transition)
		return 0;
	if (!sc->owner.launch(sc->owner.ctx, plan))
		return 0;
	uint32_t mhiStatus = 0;
	if (!sc->owner.transition(sc->owner.ctx, HES_MHI_READY, &mhiStatus) ||
	    !hes_wcn_fw_transition(rt, mhiStatus))
		return 0;
	if (!sc->owner.transition(sc->owner.ctx, HES_MHI_M0, &mhiStatus) ||
	    !hes_wcn_fw_transition(rt, mhiStatus))
		return 0;
	// Channel activation and NEW_SERVER discovery are driven by the owner once
	// MHI enters M0; fail closed if no valid datagram is supplied.
	return 0;
}

void stageFinish(void *ctx, bool attached)
{
	auto *sc = static_cast<StageContext *>(ctx);
	if (!sc)
		return;
	if (!attached) {
		if (sc->owner.shutdown)
			(void)sc->owner.shutdown(sc->owner.ctx);
		if (baldur_ethernet_wifi_link)
			baldur_ethernet_wifi_link(false);
		sc->linkUp = false;
		sc->claimed = false;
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
	if (!sc || !rt || !sc->owner.doorbell || !sc->owner.producer || !txBytes ||
	    txBytes > sc->stage.ipcr.tx_cap || !sc->stage.ipcr.rx)
		return 0;
	// Without a live WLFW transport ring mapping, refuse speculative TX.
	(void)sc->stage.ipcr.tx;
	return 0;
}

int stageOutput(mbuf_t)
{
	// WMI/HTT data path is not yet active; keep TX fail-closed.
	return ENETDOWN;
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
	if (!owner || !owner->reserve || !owner->launch || !owner->transition ||
	    !owner->doorbell || !owner->producer || !owner->shutdown)
		return false;
	if (__atomic_exchange_n(&gBusy, 1U, __ATOMIC_ACQ_REL))
		return false;
	gCtx.owner = *owner;
	gCtx.se5RootHz = owner->se5_root_hz;
	gCtx.ownerBound = true;
	__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
	return true;
}

extern "C" struct hes_wcn_wifi_stage *hes_wcn_staged_kiwi_v2(void)
{
	if (!gCtx.ownerBound)
		return nullptr;
	if (__atomic_exchange_n(&gBusy, 1U, __ATOMIC_ACQ_REL))
		return nullptr;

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

	const size_t amssAligned = pageRoundUp(amssLen);
	const size_t m3Aligned = pageRoundUp(m3Len);
	const size_t vecBytes = HES_WCN_DMA_PAGE;
	const size_t total = amssAligned + m3Aligned + vecBytes;
	if (total > HES_WCN_POOL_SIZE) {
		resetWifiStageLocked();
		__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
		return nullptr;
	}

	uint64_t arenaPhys = 0, txPhys = 0, rxPhys = 0, evPhys = 0;
	if (!allocDmaBuffer(gCtx.arena, total, &arenaPhys) ||
	    !allocDmaBuffer(gCtx.ipcrTx, HES_WCN_DATA_MAX, &txPhys) ||
	    !allocDmaBuffer(gCtx.ipcrRx, HES_WCN_DATA_MAX, &rxPhys) ||
	    !allocDmaBuffer(gCtx.eventBuf, HES_WCN_DMA_PAGE, &evPhys)) {
		resetWifiStageLocked();
		__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
		return nullptr;
	}
	(void)txPhys;
	(void)rxPhys;
	(void)evPhys;

	uint8_t *base = static_cast<uint8_t *>(gCtx.arena->getBytesNoCopy());
	memcpy(base, amss, amssLen);
	memcpy(base + amssAligned, m3, m3Len);

	// Use reserved aperture offset past MSI page; owner maps arena at this IOVA.
	const uint64_t iovaBase = HES_WCN_IOVA_BASE + HES_WCN_MSI_SIZE;
	memset(&gCtx.stage, 0, sizeof(gCtx.stage));
	gCtx.stage.images.amss = {base, amssLen, iovaBase};
	gCtx.stage.images.m3 = {base + amssAligned, m3Len, iovaBase + amssAligned};
	gCtx.stage.images.vectors = base + amssAligned + m3Aligned;
	gCtx.stage.images.vector_cap = vecBytes;
	gCtx.stage.images.vector_dma = iovaBase + amssAligned + m3Aligned;
	gCtx.stage.images.sequence = 1U;

	hes_wcn_fw_plan plan = {};
	if (!hes_wcn_stage_prepare(&gCtx.stage.images, bdf, bdfLen, &plan)) {
		resetWifiStageLocked();
		__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
		return nullptr;
	}
	(void)arenaPhys;

	gCtx.stage.client.bdf = bdf;
	gCtx.stage.client.bdf_size = bdfLen;
	gCtx.stage.client.m3_dma = gCtx.stage.images.m3.dma;
	gCtx.stage.client.m3_size = gCtx.stage.images.m3.size;

	gCtx.stage.ipcr.ctx = &gCtx;
	gCtx.stage.ipcr.tx = static_cast<uint8_t *>(gCtx.ipcrTx->getBytesNoCopy());
	gCtx.stage.ipcr.tx_cap = HES_WCN_DATA_MAX;
	gCtx.stage.ipcr.rx = static_cast<uint8_t *>(gCtx.ipcrRx->getBytesNoCopy());
	gCtx.stage.ipcr.rx_cap = HES_WCN_DATA_MAX;
	gCtx.stage.ipcr.exchange = stageIpcrExchange;

	gCtx.stage.claim = stageClaim;
	gCtx.stage.boot = stageBoot;
	gCtx.stage.finish = stageFinish;
	gCtx.stage.output = stageOutput;
	gCtx.stage.request = stageRequest;
	gCtx.stage.kernel_request = stageKernelRequest;
	gCtx.wifiReady = true;

	__atomic_store_n(&gBusy, 0U, __ATOMIC_RELEASE);
	return &gCtx.stage;
}

extern "C" const struct hes_wcn_bt_stage *hes_wcn_staged_hmtbtfw20(void)
{
	if (!gCtx.se5RootHz)
		return nullptr;
	const uint8_t *btData = nullptr;
	uint32_t btLen = 0;
	if (!fetchCachedBlob("hmtbtfw20.tlv", nullptr, &btData, &btLen) ||
	    !hes_wcn_stage_blob(HES_WCN_BT_PATCH, btData, btLen))
		return nullptr;
	gCtx.bt.file = btData;
	gCtx.bt.size = btLen;
	gCtx.bt.set_rate = setUartRate;
	gCtx.btReady = true;
	return &gCtx.bt;
}
