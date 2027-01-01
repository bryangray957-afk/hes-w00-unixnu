# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Exercise production Stage lifetime paths with host IOKit substitutes.

Requires a POSIX host and GCC-compatible C/C++ compilers with ASan/UBSan.
This does not validate IOKit itself, cache coherence or hardware shutdown.
"""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

COMMON = r"""
#pragma once
#include <stdint.h>
#include <assert.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
using IOOptionBits = unsigned long;
using IOByteCount = size_t;
inline unsigned hostAlive, hostReleased, hostComplete, hostAttempts;
inline bool hostFailPrepare, hostFailTableAlloc, hostFailTablePrepare, hostOverlapPhys, hostShortTable;
constexpr IOOptionBits kIODirectionInOut=1, kIOMemoryMapperNone=2, kIOMemoryPhysicallyContiguous=4;
constexpr IOOptionBits kIOMapWriteCombineCache=0x400;
constexpr int kIOReturnSuccess=0;
constexpr void *kernel_task=nullptr;
struct IOBufferMemoryDescriptor {
  void *p; size_t n; uint64_t dma; unsigned attempt;
  static IOBufferMemoryDescriptor *inTaskWithPhysicalMask(void *,IOOptionBits options,size_t n,uint64_t) {
    assert(options==(kIODirectionInOut | kIOMemoryMapperNone | kIOMemoryPhysicallyContiguous | kIOMapWriteCombineCache));
    ++hostAttempts; if(hostFailTableAlloc && hostAttempts==2) return nullptr;
    auto *d=new IOBufferMemoryDescriptor; d->p=aligned_alloc(4096,n); d->n=n;
    d->attempt=hostAttempts; d->dma=0x120000000ULL+(hostAttempts-1)*0x4000000ULL;
    if(hostOverlapPhys && hostAttempts==2) d->dma=0x120000000ULL;
    if(!d->p) { delete d; return nullptr; } ++hostAlive; return d;
  }
  int prepare() { return hostFailPrepare || (hostFailTablePrepare && attempt==2) ? 1 : 0; }
  void complete() { ++hostComplete; }
  void release() { --hostAlive; ++hostReleased; free(p); delete this; }
  void *getBytesNoCopy() { return p; }
  size_t getLength() { return n; }
  uint64_t getPhysicalSegment(unsigned,IOByteCount *len,IOOptionBits) {
    *len=n-(hostShortTable && attempt==2 ? 1U : 0U); return dma;
  }
};
#define OSSafeReleaseNULL(x) do { if(x) { (x)->release(); (x)=nullptr; } } while(0)
inline void IOSleep(unsigned) {}
inline uint64_t mach_absolute_time() { return 1000000000ULL; }
inline void absolutetime_to_nanoseconds(uint64_t n,uint64_t *out) { *out=n; }
using mbuf_t=void *;
"""

HARNESS = r"""
#include "common.h"
#include <assert.h>
#include "HesWcn7850Stage.cpp"
#include "HesWcn7850Wire.h"
static unsigned mode, shutdowns, callbacks;
static uint8_t elf[88], m3[16], bdf[2];
extern "C" int baldur_addon_fw_get_cached(const char *name,const uint8_t **p,uint32_t *n) {
  if(!strcmp(name,"amss.bin")) { *p=elf; *n=sizeof(elf); return 0; }
  if(!strcmp(name,"m3.bin")) { *p=m3; *n=sizeof(m3); return 0; }
  if(!strcmp(name,"bdwlan.elf")) { *p=bdf; *n=sizeof(bdf); return 0; } return -1;
}
extern "C" void baldur_ethernet_wifi_link(bool up) { assert(!up); }
extern "C" void baldur_ethernet_wifi_speed(uint64_t) {}
static bool reserve(void *,const hes_wcn_image *arena,const hes_wcn_smmu_map *map,
                    const hes_wcn_wifi_stage *s,hes_wcn_stage_grant *out) {
  assert(arena->size==s->dma_layout.bytes && arena->dma==0x120000000ULL);
  assert(map->ttbr0==0x124000000ULL && map->phys==arena->dma && map->bytes==arena->size);
  assert(map->iova==s->dma_layout.base && map->table_bytes==gCtx.tables->getLength());
  assert(map->msi_phys==0x17050040 && map->msi_iova==0x98000040);
  assert(get64(static_cast<uint8_t *>(gCtx.tables->getBytesNoCopy())+16)==(map->ttbr0+4096U+3U));
  assert(get64(static_cast<uint8_t *>(gCtx.tables->getBytesNoCopy())+8192)==0x0060000017050e47ULL);
  if(mode==5) return false;
  *out={}; out->reservation.ncb=8; out->reservation.rc_sid=HES_WCN_RC_SID;
  out->reservation.ep_sid=HES_WCN_EP_SID; out->reservation.context.ttbr0=map->ttbr0;
  if(mode==10 || mode==11) out->reservation.context.ttbr0+=4096;
  out->reservation.context.bank=3; out->reservation.context.asid=12;
  out->node=1; out->port=0x4000;
  if(mode==2 || mode==3) out->reservation.ncb=1;
  return true;
}
static bool launch(void *,const hes_wcn_fw_plan *) { ++callbacks; return mode>=8; }
static bool transition(void *,enum hes_wcn_mhi_state state,uint32_t *status) {
  ++callbacks; if(mode!=9) return false;
  *status=state==HES_MHI_READY ? 0x101 : 0x200; return true;
}
static bool db(void *,hes_wcn_ring_id,uint64_t) { ++callbacks; return false; }
static bool prod(void *,hes_wcn_ring_id,uint64_t *) { ++callbacks; return false; }
static bool shutdown(void *) { ++shutdowns; return mode!=3 && mode!=4 && mode!=11; }
int main(int argc,char **argv) {
  assert(argc==2); mode=(unsigned)atoi(argv[1]); hostFailPrepare=mode==6;
  hostFailTableAlloc=mode==12; hostFailTablePrepare=mode==13;
  hostOverlapPhys=mode==14; hostShortTable=mode==15;
  memcpy(elf,"\177ELF\1\1\1",7); put32(elf+20,1); put32(elf+28,52);
  put16(elf+40,52); put16(elf+42,32); put16(elf+44,1);
  put32(elf+52,1); put32(elf+56,84); put32(elf+68,4); put32(elf+72,4);
  hes_wcn_stage_owner o={nullptr,0,reserve,launch,transition,db,prod,shutdown,HES_WCN_MSI_TARGET};
  if(mode==17) { o.msi_target=0x08000000; assert(!hes_wcn_stage_bind(&o)); o.msi_target=HES_WCN_MSI_TARGET; }
  if(mode==21) { o.msi_target=0x17050000; assert(!hes_wcn_stage_bind(&o)); o.msi_target=HES_WCN_MSI_TARGET; }
  if(mode==16) o.msi_target=0;
  assert(hes_wcn_stage_bind(&o)); assert(!hes_wcn_stage_bind(&o));
  if(mode==18) o.msi_target=0; /* Caller cannot change the copied grant. */
  auto *s=hes_wcn_staged_kiwi_v2();
  if(mode==16) { assert(!s && !hostAttempts && !shutdowns); return 0; }
  if(mode==6) { assert(!s && !hostAlive && hostReleased==1 && !shutdowns); return 0; }
  if(mode>=12 && mode<=15) {
    assert(!s && !hostAlive && !shutdowns && !callbacks);
    assert(hostReleased==(mode==12 ? 1U : 2U));
    assert(hostComplete==(mode<=13 ? 1U : 2U)); return 0;
  }
  assert(s && hostAlive==2 && !s->output);
  assert(s==hes_wcn_staged_kiwi_v2() && hostAlive==2);
  assert(s->ipcr.tx==static_cast<uint8_t *>(gCtx.arena->getBytesNoCopy())+s->dma_layout.region[HES_DMA_TX_BUFFER].offset);
  if(mode==19) gCtx.mapping.msi_phys=0;
  if(mode==20) gCtx.mapping.msi_iova+=4096;
  bool claimed=s->claim(s->ipcr.ctx);
  assert(claimed==(mode==1 || mode==4 || (mode>=7 && mode<=9) || mode==17 || mode==18 || mode==21));
  if(claimed) {
    assert(!hes_wcn_staged_kiwi_v2());
    if(mode>=7 && mode<=9) {
      hes_wcn_fw_plan plan={}; assert(hes_wcn_fw_prepare(&s->images,&plan));
      assert(hes_wcn_fw_init(&s->runtime,&plan,s->rings));
      assert(!s->boot(s->ipcr.ctx,&plan,&s->runtime));
      assert(callbacks==(mode==7 ? 1U : mode==8 ? 2U : 4U));
      if(mode==9) assert(s->transport.failed);
    }
    s->finish(s->ipcr.ctx,false);
  }
  if(mode==3 || mode==4 || mode==11) {
    assert(gCtx.claimed && gCtx.quarantined && shutdowns==1);
    auto *retained=gCtx.arena; auto *tables=gCtx.tables; resetWifiStageLocked();
    assert(gCtx.arena==retained && gCtx.tables==tables && hostAlive==2 && !hostReleased);
    assert(!hes_wcn_staged_kiwi_v2() && !hes_wcn_stage_bind(&o));
    uint64_t p=0; assert(!stageDoorbell(&gCtx,HES_RING_TX,0));
    assert(!stageProducer(&gCtx,HES_RING_DATA_EVENT,&p) && !callbacks);
  } else {
    assert(!gCtx.claimed && !gCtx.quarantined); resetWifiStageLocked();
    assert(!hostAlive && hostReleased==2 && hostComplete==2);
    assert(shutdowns==((mode==5 || mode==19 || mode==20) ? 0U : 1U));
  }
  return 0;
}
"""


class StageLifetime(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix='hes-wcn-stage-')
        cls.addClassCleanup(cls.temp.cleanup)
        directory = Path(cls.temp.name)
        wireless = Path(__file__).resolve().parents[1] / 'package/HesWireless'
        (directory / 'common.h').write_text(COMMON, encoding='utf-8')
        for name in ('IOKit/IOBufferMemoryDescriptor.h', 'IOKit/IOLib.h',
                     'kern/clock.h', 'mach/mach_time.h', 'sys/kpi_mbuf.h'):
            target = directory / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text('#include "common.h"\n', encoding='utf-8')
        (directory / 'sys/errno.h').write_text('#include <errno.h>\n', encoding='utf-8')
        harness = directory / 'stage.cpp'
        harness.write_text(HARNESS, encoding='utf-8')
        flags = ['-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                 '-fno-omit-frame-pointer', '-I' + str(wireless)]
        cc = shlex.split(os.environ.get('CC', 'gcc'))
        cxx = shlex.split(os.environ.get('CXX', 'g++'))
        objects = []
        for name in ('Proto', 'Qmi', 'Fw', 'Transport', 'StageProto', 'BtFw', 'BtUart', 'Tables'):
            obj = directory / (name + '.o')
            cls.checked(cc + ['-std=c11'] + flags + ['-c',
                        str(wireless / ('HesWcn7850' + name + '.c')), '-o', str(obj)])
            objects.append(str(obj))
        cls.binary = directory / 'stage-test'
        cls.checked(cxx + ['-std=c++17', '-DKERNEL', '-Dweak_import=weak',
                    '-I' + str(directory)] + flags + [str(harness)] + objects +
                    ['-o', str(cls.binary)])

    @staticmethod
    def checked(command):
        result = subprocess.run(command, capture_output=True, text=True, timeout=30)
        if result.returncode:
            raise AssertionError('Stage host check failed:\n' + result.stdout + result.stderr)

    def run_case(self, case):
        self.checked([str(self.binary), str(case)])


def stage_case(case):
    def test(self):
        self.run_case(case)
    return test


for number, label in enumerate((
        'normal_claim_release', 'invalid_grant_shutdown', 'invalid_grant_quarantine',
        'failed_shutdown_retains_dma', 'reservation_refused', 'prepare_failed',
        'launch_failed', 'ready_failed', 'producer_failed',
        'wrong_root_shutdown', 'wrong_root_quarantine', 'table_allocation_failed',
        'table_prepare_failed', 'table_physical_overlap', 'table_segment_truncated',
        'no_msi_grant_no_wifi_allocations', 'reject_unresolved_msi_target', 'copy_msi_target',
        'missing_msi_mapping_before_claim', 'wrong_msi_iova_before_claim',
        'reject_translation_frame_base_as_doorbell'), start=1):
    setattr(StageLifetime, 'test_' + label, stage_case(number))


if __name__ == '__main__':
    unittest.main()
