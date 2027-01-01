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
static unsigned mode, shutdowns, callbacks, ownerReleases;
static uint8_t elf[88], m3[16], bdf[2];
static uint8_t btPatch[244], btNvm[64];
static bool btPatchAvailable=true, btNvmAvailable=true;
static unsigned btPatchLen=sizeof(btPatch), btNvmLen=50;
static unsigned btStops, btRests, btWrites, btCmds, btSleeps;
static uint32_t btStatus=1U<<12, btM=0x11, btS=0x11, btTxFifo, btRxFifo;
static uint8_t btTx[4+255], btRx[32];
static size_t btTxLen, btTxPos, btRxLen, btRxPos;
static bool btSeOff;
static hes_wcn_bt_uart_session btUartState;
static uint32_t btCtrl, btRfr, btIrq;
static void owner_release(void *,const hes_wcn_qmi_mem_grant *) { ++ownerReleases; }
static const hes_wcn_qmi_mem_owner mem_owner={nullptr,nullptr,owner_release};
extern "C" int baldur_addon_fw_get_cached(const char *name,const uint8_t **p,uint32_t *n) {
  if(!strcmp(name,"amss.bin")) { *p=elf; *n=sizeof(elf); return 0; }
  if(!strcmp(name,"m3.bin")) { *p=m3; *n=sizeof(m3); return 0; }
  if(!strcmp(name,"bdwlan.elf")) { *p=bdf; *n=sizeof(bdf); return 0; }
  if(!strcmp(name,"hmtbtfw20.tlv") && btPatchAvailable) {
    *p=btPatch; *n=btPatchLen; return 0;
  }
  if(!strcmp(name,"hmtnv20.bin") && btNvmAvailable) {
    *p=btNvm; *n=btNvmLen; return 0;
  }
  return -1;
}
extern "C" void baldur_ethernet_wifi_link(bool up) { assert(!up); }
extern "C" void baldur_ethernet_wifi_speed(uint64_t) {}
static bool btStop(void *) {
  ++btStops;
  assert(btTxPos==btTxLen);
  btStatus=0;
  btTxFifo=btRxFifo=0;
  return true;
}
static bool btRestart(void *) {
  ++btRests;
  btStatus=1U<<12;
  return true;
}
static void btQueue(const uint8_t *ev,size_t n) {
  assert(btRxPos==btRxLen && n<=sizeof(btRx));
  memcpy(btRx,ev,n); btRxLen=n; btRxPos=0;
}
static void btRespond(const uint8_t *cmd,size_t len) {
  uint16_t op=get16(cmd+1);
  const uint8_t *p=cmd+4;
  size_t plen=len-4;
  static const uint8_t seg[]={4,0x0e,5,1,0,0xfc,0,0x1e};
  static const uint8_t logcc[]={4,0x0e,4,1,0x17,0xfc,0};
  static const uint8_t resetcc[]={4,0x0e,4,1,0x03,0x0c,0};
  static const uint8_t buildcc[]={4,0x0e,8,1,0,0xfc,0,0x20,2,'T','1'};
  static const uint8_t lvercc[]={4,0x0e,12,1,0x01,0x10,
                                 0x00,0x0c,0x34,0x12,0x0d,0x1d,0x00,0x78,0x56};
  static const uint8_t bdcc[]={4,0x0e,10,1,0x09,0x10,
                               0x00,0x10,0x20,0x30,0x40,0x50,0x60};
  if(op==0xfc48) return;
  if(op==0xfc17 && plen==2 && p[0]==0x14 && p[1]==0) { btQueue(logcc,sizeof(logcc)); return; }
  if(op==0x0c03 && !plen) { btQueue(resetcc,sizeof(resetcc)); return; }
  if(op==0x1001 && !plen) { btQueue(lvercc,sizeof(lvercc)); return; }
  if(op==0x1009 && !plen) { btQueue(bdcc,sizeof(bdcc)); return; }
  if(op==0xfc00 && plen==1 && p[0]==0x23) {
    const uint8_t bid[]={4,0x0e,8,1,0,0xfc,0,0x23,0x7f,0x12,0x34};
    btQueue(bid,sizeof(bid)); return;
  }
  if(op==0xfc00 && plen==1 && p[0]==0x20) { btQueue(buildcc,sizeof(buildcc)); return; }
  if(op==0xfc00 && plen>=3 && p[0]==0x1e) { btQueue(seg,sizeof(seg)); return; }
  assert(!"unexpected staged BT command");
}
static bool btRead(void *ctx,uint64_t pa,uint32_t *v) {
  assert(ctx==nullptr);
  if(pa>=HES_WCN_GCC_QUP3 && pa<=HES_WCN_GCC_QUP3+0x1c) { *v=1; return true; }
  if(pa==HES_WCN_GCC_SE5) { *v=btSeOff ? 1U<<31 : 1; return true; }
  if(pa==HES_WCN_QUP3_BASE+4) { *v=1; return true; }
  switch(pa-HES_WCN_BT_UART_BASE) {
  case 0x40: *v=btStatus; return true;
  case 0x48: *v=btM; return true;
  case 0x4c: *v=btS; return true;
  case 0x68: *v=0x200; return true;
  case 0x260: case 0x284: *v=0x4380e; return true;
  case 0x264: case 0x288: *v=0xc3e0e; return true;
  case 0x268: case 0x28c: *v=8; return true;
  case 0x630: *v=1U<<27; return true;
  case 0x604: *v=0; return true;
  case 0x634: *v=btCtrl; return true;
  case 0x2ac: *v=btRfr; return true;
  case 0x640: *v=btIrq; return true;
  case 0x800: *v=btTxFifo; return true;
  case 0x64: case 0x258: case 0x25c: case 0x26c: case 0x280:
  case 0x610: *v=0; return true;
  case 0x804: {
    if(btRxFifo) { *v=btRxFifo; return true; }
    size_t bytes=btRxLen-btRxPos;
    *v=(uint32_t)((bytes+3)/4);
    if(*v==1) {
      unsigned valid=(unsigned)(bytes%4);
      if(!valid) valid=4;
      *v|=0x80000000U|(valid<<28);
    }
    return true;
  }
  case 0x780: {
    size_t bytes=btRxLen-btRxPos;
    assert(bytes);
    *v=0;
    for(unsigned i=0;i<4&&bytes;++i,--bytes)
      *v|=(uint32_t)btRx[btRxPos++]<<(8*i);
    if(btRxPos==btRxLen) { btRxPos=btRxLen=0; }
    return true;
  }
  default: return false;
  }
}
static bool btWrite(void *ctx,uint64_t pa,uint32_t v) {
  assert(ctx==nullptr);
  switch(pa-HES_WCN_BT_UART_BASE) {
  case 0x48: ++btWrites; btM=v; return true;
  case 0x4c: ++btWrites; btS=v; return true;
  case 0x2ac: btRfr=v; return true;
  case 0x634:
    assert(v==4 && btRfr==0x80000002U && !btTxFifo && !btRxFifo);
    ++btStops; btStatus=0; btCtrl=0; btIrq|=1U<<4; return true;
  case 0x648: btIrq&=~v; return true;
  case 0x630:
    assert(v==(1U<<27) && btRfr==0x80000002U && !btStatus && !btCtrl);
    ++btRests; btStatus=1U<<12; return true;
  case 0x270:
    assert(v && v<=sizeof(btTx) && btTxPos==btTxLen);
    btTxLen=v; btTxPos=0; return true;
  case 0x600:
    assert(v==(1U<<27) && btTxLen); return true;
  case 0x700:
    assert(btTxPos<btTxLen);
    for(unsigned i=0;i<4&&btTxPos<btTxLen;++i,v>>=8)
      btTx[btTxPos++]=(uint8_t)v;
    assert(!v);
    if(btTxPos==btTxLen) { ++btCmds; btRespond(btTx,btTxLen); }
    return true;
  default: return false;
  }
}
static void btSleep(void *,unsigned ms) { btSleeps+=ms; }
static void buildBtBlobs() {
  memset(btPatch,0,sizeof(btPatch));
  put32(btPatch,HES_BT_PATCH | (uint32_t)(sizeof(btPatch)-4)<<8);
  put32(btPatch+4,(uint32_t)sizeof(btPatch)-4);
  put32(btPatch+8,(uint32_t)sizeof(btPatch)-28);
  btPatch[14]=2; /* source signed mode value preserved as fixture input */
  memset(btNvm,0,sizeof(btNvm));
  put32(btNvm,HES_BT_NVM | 46U<<8);
  put16(btNvm+4,2); put16(btNvm+6,6);
  const uint8_t addr[6]={0x10,0x20,0x30,0x40,0x50,0x60};
  memcpy(btNvm+16,addr,6);
  put16(btNvm+22,17); put16(btNvm+24,3);
  btNvm[34]=1; btNvm[35]=0; btNvm[36]=0;
  put16(btNvm+37,27); put16(btNvm+39,1);
  btNvm[49]=2;
}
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
static bool shutdown(void *) { ++shutdowns; return mode!=3 && mode!=4 && mode!=11 && mode!=31; }
int main(int argc,char **argv) {
  assert(argc==2); mode=(unsigned)atoi(argv[1]); hostFailPrepare=mode==6;
  hostFailTableAlloc=mode==12; hostFailTablePrepare=mode==13;
  hostOverlapPhys=mode==14; hostShortTable=mode==15;
  memcpy(elf,"\177ELF\1\1\1",7); put32(elf+20,1); put32(elf+28,52);
  put16(elf+40,52); put16(elf+42,32); put16(elf+44,1);
  put32(elf+52,1); put32(elf+56,84); put32(elf+68,4); put32(elf+72,4);
  buildBtBlobs();
  hes_wcn_stage_owner o={nullptr,0,reserve,launch,transition,db,prod,shutdown,
                          HES_WCN_MSI_TARGET,btStop,btRestart};
  if((mode>=32 && mode<=36) || mode==38) {
    const hes_wcn_stage_owner btOnly={nullptr,48000000ULL,nullptr,nullptr,
        nullptr,nullptr,nullptr,nullptr,0,btStop,btRestart};
    if(mode==33) {
      /* All 62 partial Wi-Fi groups must fail even with complete BT. */
      for(unsigned mask=1;mask<63;++mask) {
        auto partial=btOnly;
        if(mask&1) partial.reserve=reserve;
        if(mask&2) partial.launch=launch;
        if(mask&4) partial.transition=transition;
        if(mask&8) partial.doorbell=db;
        if(mask&16) partial.producer=prod;
        if(mask&32) partial.shutdown=shutdown;
        assert(!hes_wcn_stage_bind(&partial) && !gCtx.ownerBound);
      }
    }
    if(mode==34) {
      assert(!hes_wcn_stage_bind(nullptr));
      hes_wcn_stage_owner empty={};
      assert(!hes_wcn_stage_bind(&empty));
      auto partial=btOnly; partial.se5_root_hz=0;
      assert(!hes_wcn_stage_bind(&partial));
      partial=btOnly; partial.bt_uart_stop=nullptr;
      assert(!hes_wcn_stage_bind(&partial));
      partial=btOnly; partial.bt_uart_restart=nullptr;
      assert(!hes_wcn_stage_bind(&partial));
    }
    if(mode==38) {
      const uint64_t roots[]={1ULL,7372800ULL,1000000000000ULL};
      for(uint64_t hz: roots) {
        auto bad=btOnly; bad.se5_root_hz=hz;
        assert(!hes_wcn_stage_bind(&bad) && !gCtx.ownerBound);
      }
    }
    o=btOnly;
    if(mode==35) o.msi_target=HES_WCN_MSI_TARGET;
    assert(hes_wcn_stage_bind(&o) && !hes_wcn_stage_bind(&o));
    assert(!hes_wcn_staged_kiwi_v2() && !hostAttempts && !callbacks && !shutdowns);
    if(mode==36) {
      __atomic_store_n(&gBusy,1U,__ATOMIC_RELEASE);
      assert(!hes_wcn_staged_hmtbtfw20() && !gCtx.btReady);
      __atomic_store_n(&gBusy,0U,__ATOMIC_RELEASE);
    }
    const auto *bt=hes_wcn_staged_hmtbtfw20();
    assert(bt && bt->file==btPatch && bt->nvm==btNvm && bt->set_rate);
    assert(bt->lifecycle.stop==btStop && bt->lifecycle.restart==btRestart);
    /* Once published, the handoff is stable even if the cache changes. */
    btPatchAvailable=btNvmAvailable=false;
    assert(hes_wcn_staged_hmtbtfw20()==bt && gCtx.btReady);
    assert(bt->file==btPatch && bt->nvm==btNvm);
    assert(!hostAttempts && !callbacks && !shutdowns);
    return 0;
  }
  if(mode==17) { o.msi_target=0x08000000; assert(!hes_wcn_stage_bind(&o)); o.msi_target=HES_WCN_MSI_TARGET; }
  if(mode==21) { o.msi_target=0x17050000; assert(!hes_wcn_stage_bind(&o)); o.msi_target=HES_WCN_MSI_TARGET; }
  if(mode==16) o.msi_target=0;
  if((mode>=22 && mode<=28) || mode==37 || mode==39) {
    o.se5_root_hz=48000000ULL;
    if(mode==23) btNvmAvailable=false;
    if(mode==24) btPatchAvailable=false;
    if(mode==25) btNvm[34]|=0x80;
    if(mode==26) btPatch[14]=4;
    if(mode==27) { o.bt_uart_stop=nullptr; o.bt_uart_restart=nullptr; }
    if(mode==28) o.se5_root_hz=0;
    if(mode==39) o.se5_root_hz=7372800ULL;
    if(mode==37) {
      const hes_wcn_bt_io io={nullptr,btRead,btWrite,btSleep};
      assert(hes_wcn_bt_uart_init(&btUartState,&io));
      o.ctx=&btUartState;
      o.bt_uart_stop=hes_wcn_bt_uart_stop;
      o.bt_uart_restart=hes_wcn_bt_uart_restart;
      o.reserve=nullptr; o.launch=nullptr; o.transition=nullptr;
      o.doorbell=nullptr; o.producer=nullptr; o.shutdown=nullptr; o.msi_target=0;
    }
  }
  assert(hes_wcn_stage_bind(&o)); assert(!hes_wcn_stage_bind(&o));
  if(mode==18) o.msi_target=0; /* Caller cannot change the copied grant. */
  if((mode>=22 && mode<=28) || mode==37 || mode==39) {
    if(mode==22 || mode==37) {
      const hes_wcn_bt_stage *bt=hes_wcn_staged_hmtbtfw20();
      assert(bt==&gCtx.bt && bt && gCtx.btReady);
      assert(bt->file==btPatch && bt->size==btPatchLen);
      assert(bt->nvm==btNvm && bt->nvm_size==btNvmLen);
      assert(bt->set_rate && bt->lifecycle.ctx==o.ctx);
      assert(bt->lifecycle.stop==o.bt_uart_stop && bt->lifecycle.restart==o.bt_uart_restart);
      struct hes_wcn_bt_setup setup={};
      assert(hes_wcn_bt_setup_init(&setup,bt->file,bt->size,
                                   bt->nvm,bt->nvm_size));
      const struct hes_wcn_bt_io io={nullptr,btRead,btWrite,btSleep};
      /* Full immutable patch+NVM handoff through the Stage callbacks. */
      assert(hes_wcn_bt_setup_run(&setup,&io,bt->set_rate,&bt->lifecycle));
      assert(setup.done && !setup.failed && setup.phase==HES_BT_SETUP_DONE);
      assert(setup.patch_sent==2 && setup.nvm_sent==1 && setup.bdaddr_match);
      assert(setup.board_id==0x1234 && btCmds==10);
      assert(btStops==1 && btRests==1 && btWrites==2 && btSleeps==20);
      assert(btStatus==(1U<<12) && btM==0x11 && btS==0x11);
      assert(bt->file==btPatch && btPatch[14]==2); /* input never rewritten */
      if(mode==37) {
        assert(btUartState.phase==HES_BT_UART_RUNNING && !btUartState.quiesced);
        assert(!btRfr && !btCtrl && !btIrq);
        assert(!hes_wcn_staged_kiwi_v2() && !hostAttempts && !callbacks && !shutdowns);
        return 0;
      }
      btStatus=1U<<12; btM=btS=0x11; btTxFifo=btRxFifo=0; btSeOff=false;
      btStops=btRests=btWrites=btCmds=btSleeps=0;
      btTxLen=btTxPos=btRxLen=btRxPos=0;
      /* Active S_ACTIVE RX makes direct Stage rate change fail closed. */
      assert(bt->set_rate(&io,HES_BT_BAUD_DOWNLOAD)==false && !btWrites);
      /* Explicit owner stop clears both active bits before Stage writes. */
      assert(bt->lifecycle.stop(bt->lifecycle.ctx));
      assert(btStatus==0 && !btTxFifo && !btRxFifo);
      assert(bt->set_rate(&io,HES_BT_BAUD_DOWNLOAD));
      assert(btWrites==2 && btM==0x11 && btS==0x11);
      assert(btStatus==0); /* rate change does not invent active RX */
      assert(bt->lifecycle.restart(bt->lifecycle.ctx));
      assert(btStatus==(1U<<12));
      /* Nonempty FIFO or disabled SE5 clock still refuses local change. */
      assert(bt->lifecycle.stop(bt->lifecycle.ctx));
      btTxFifo=1;
      assert(bt->set_rate(&io,HES_BT_BAUD_DOWNLOAD)==false && btWrites==2);
      btTxFifo=0; btSeOff=true;
      assert(bt->set_rate(&io,HES_BT_BAUD_DOWNLOAD)==false && btWrites==2);
      btSeOff=false;
      btRxFifo=1;
      assert(bt->set_rate(&io,HES_BT_BAUD_DOWNLOAD)==false && btWrites==2);
      btRxFifo=0;
      assert(bt->set_rate(&io,9600)==false && btWrites==2);
      assert(btStops==2 && btRests==1);
    } else {
      assert(hes_wcn_staged_hmtbtfw20()==nullptr);
      assert(!gCtx.btReady && !gCtx.bt.file && !gCtx.bt.nvm);
    }
    return 0;
  }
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
  if(mode==29) {
    s->runtime.qmi.config.mem_owner=&mem_owner;
    s->runtime.qmi.mem_count=1;
    s->runtime.qmi.mem[0]={0x9a000000ULL,4096,1};
    s->runtime.qmi.mem_size[0]=4096;
    s->runtime.qmi.mem_requested=true; s->runtime.qmi.mem_acknowledged=true;
    s->runtime.qmi.phase=HES_WLFW_DONE;
    s->runtime.qmi.fw_ready=true; s->runtime.qmi.fw_mem_ready=true;
  }
  bool claimed=mode==29 ? false : s->claim(s->ipcr.ctx);
  assert(claimed==(mode==1 || mode==4 || (mode>=7 && mode<=9) || mode==17 || mode==18 || mode==21 || mode==30 || mode==31));
  if(claimed) {
    assert(!hes_wcn_staged_kiwi_v2());
    if(mode>=7 && mode<=9) {
      hes_wcn_fw_plan plan={}; assert(hes_wcn_fw_prepare(&s->images,&plan));
      assert(hes_wcn_fw_init(&s->runtime,&plan,s->rings));
      assert(!s->boot(s->ipcr.ctx,&plan,&s->runtime));
      assert(callbacks==(mode==7 ? 1U : mode==8 ? 2U : 4U));
      if(mode==9) assert(s->transport.failed);
    }
    if(mode==30 || mode==31) {
      s->runtime.qmi.config.mem_owner=&mem_owner;
      s->runtime.qmi.mem_count=1;
      s->runtime.qmi.mem[0]={0x9a000000ULL,4096,1};
      s->runtime.qmi.mem_size[0]=4096;
      s->runtime.qmi.mem_requested=true; s->runtime.qmi.mem_acknowledged=true;
      s->runtime.qmi.phase=HES_WLFW_DONE;
      s->runtime.qmi.fw_ready=true; s->runtime.qmi.fw_mem_ready=true;
    }
    s->finish(s->ipcr.ctx,false);
    if(mode==30) {
      assert(gCtx.claimed==false && !gCtx.quarantined);
      assert(ownerReleases==1 && hes_wcn_qmi_fresh(&s->runtime.qmi));
      assert(s->runtime.qmi.phase==HES_WLFW_UNINIT && !s->runtime.qmi.fw_ready);
    }
    if(mode==31) {
      assert(gCtx.claimed && gCtx.quarantined && ownerReleases==0);
      assert(s->runtime.qmi.mem_count==1 && s->runtime.qmi.phase==HES_WLFW_DONE &&
             s->runtime.qmi.fw_ready && s->runtime.qmi.fw_mem_ready);
    }
  }
  if(mode==3 || mode==4 || mode==11 || mode==29 || mode==31) {
    if(mode==29) assert(!gCtx.claimed && !gCtx.quarantined && shutdowns==0);
    else assert(gCtx.claimed && gCtx.quarantined && shutdowns==1);
    auto *retained=gCtx.arena; auto *tables=gCtx.tables; resetWifiStageLocked();
    assert(gCtx.quarantined);
    assert(gCtx.arena==retained && gCtx.tables==tables && hostAlive==2 && !hostReleased);
    assert(!hes_wcn_staged_kiwi_v2() && !hes_wcn_stage_bind(&o));
    uint64_t p=0; assert(!stageDoorbell(&gCtx,HES_RING_TX,0));
    assert(!stageProducer(&gCtx,HES_RING_DATA_EVENT,&p) && !callbacks);
    if(mode==29 || mode==31) {
      assert(s->runtime.qmi.mem_count==1 && ownerReleases==0);
      assert(!hes_wcn_qmi_retire_memory(&s->runtime.qmi,false) && ownerReleases==0);
      assert(hes_wcn_qmi_retire_memory(&s->runtime.qmi,true) && ownerReleases==1);
      assert(hes_wcn_qmi_fresh(&s->runtime.qmi));
    }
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
for number, label in enumerate((
        'staged_bt_handoff_requires_owner_lifecycle',
        'staged_bt_missing_nvm_fails', 'staged_bt_missing_patch_fails',
        'staged_bt_sleep_nvm_rejected', 'staged_bt_unsupported_mode_rejected',
        'staged_bt_missing_callbacks_rejected',
        'staged_bt_missing_se5_root_rejected'), start=22):
    setattr(StageLifetime, 'test_' + label, stage_case(number))


for number, label in enumerate((
        'live_qmi_reset_quarantines', 'finish_retires_after_shutdown',
        'failed_shutdown_retains_qmi_grants'), start=29):
    setattr(StageLifetime, 'test_' + label, stage_case(number))
for number, label in enumerate((
        'bt_only_without_wifi_callbacks_or_dma',
        'bt_does_not_mask_partial_wifi_callbacks',
        'empty_or_incomplete_bt_owner_rejected',
        'bt_only_cannot_allocate_wifi_from_msi_field',
        'bt_busy_getter_retry_and_immutable_handoff'), start=32):
    setattr(StageLifetime, 'test_' + label, stage_case(number))
setattr(StageLifetime, 'test_bt_only_full_setup_uses_production_geni_lifecycle', stage_case(37))
setattr(StageLifetime, 'test_bt_only_requires_both_representable_setup_bauds', stage_case(38))
setattr(StageLifetime, 'test_wifi_owner_with_unsupported_bt_root_cannot_publish_bt', stage_case(39))


if __name__ == '__main__':
    unittest.main()
