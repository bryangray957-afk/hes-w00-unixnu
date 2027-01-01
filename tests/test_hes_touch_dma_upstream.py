# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Exercise production completion with the real pinned QcomGeniSpi driver.

Set HES_QCOM_GENI_SPI_DIR to its checkout. Register timing is simulated;
SPI cancellation, status clearing and DMA-reset writes are real code.
"""
from pathlib import Path
import hashlib
import os
import re
import shlex
import subprocess
import tempfile
import unittest

from test_hes_touch_dma import ROOT, SOURCE, between

PREFIX = r'''
#include <cassert>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <climits>
extern "C" {
#include "GeniSpi.h"
#include "HesTouchProto.h"
}
struct Buffer { uint8_t bytes[HES_TOUCH_DMA_BYTES]{}; uint8_t *va=bytes; };
struct State {
  bool ready=true, halted=false, drained=true;
  const char *phase="on"; volatile uint8_t *engine=nullptr;
  Buffer tx,rx; geni_spi spi{}; uint64_t sleepUntil=0;
  unsigned transfers=0,recovered=0,faultStreak=0;
  unsigned lastWanted=0,lastMoved=0,lastFsr=0,lastFar=0;
  unsigned settlePolls=0,lastEngineStatus=0,lastTxReset=0,lastRxReset=0;
  int lastRc=0;
} gDma;
struct World {
  uint32_t regs[0x1000/4]{};
  unsigned tick=0, started=0, starts=0, idleAt=5, idleDelay=0;
  unsigned txAt=0,rxAt=0,txResetDelay=0,rxResetDelay=0;
  unsigned txResetAt=UINT_MAX,rxResetAt=UINT_MAX,txEnabled=0,rxEnabled=0;
  unsigned txResets=0,rxResets=0,unroutes=0,clears=0,wanted=40;
  bool txDelivered=false,rxDelivered=false,txResetDelivered=false,rxResetDelivered=false;
  bool timeout=false,ioError=false,shortRx=false,active=false;
} world;
uint32_t rd(volatile uint8_t *,uint32_t off) {
  assert(off<sizeof(world.regs));
  const unsigned age=world.tick-world.started;
  auto &value=world.regs[off/4];
  if(off==SE_GENI_STATUS) return world.active && world.tick<world.idleAt ? GENI_STATUS_M_ACTIVE : 0;
  if(off==SE_GENI_M_IRQ_STATUS && world.ioError && world.active && world.txResets==0)
    value|=GENI_M_ERRORS & (0U-GENI_M_ERRORS);
  if(off==SE_DMA_TX_IRQ_STAT) {
    if(world.active && !world.timeout && !world.txDelivered && age>=world.txAt) {
      world.txDelivered=true; value|=GENI_DMA_DONE;
    }
    if(!world.txResetDelivered && world.tick>=world.txResetAt &&
        (world.txEnabled&GENI_DMA_RESET_DONE)) {
      world.txResetDelivered=true; value|=GENI_DMA_RESET_DONE;
    }
  }
  if(off==SE_DMA_RX_IRQ_STAT) {
    if(world.active && !world.timeout && !world.rxDelivered && age>=world.rxAt) {
      world.rxDelivered=true; value|=GENI_DMA_DONE;
    }
    if(!world.rxResetDelivered && world.tick>=world.rxResetAt &&
        (world.rxEnabled&GENI_DMA_RESET_DONE)) {
      world.rxResetDelivered=true; value|=GENI_DMA_RESET_DONE;
    }
  }
  if(off==SE_DMA_TX_LEN_IN) return world.txDelivered ? world.wanted : 0;
  if(off==SE_DMA_RX_LEN_IN) return world.rxDelivered ? world.wanted-(world.shortRx ? 1U:0U) : 0;
  return value;
}
void wr(volatile uint8_t *,uint32_t off,uint32_t value) {
  assert(off<sizeof(world.regs));
  if(off==SE_DMA_TX_IRQ_EN_SET) { world.txEnabled|=value; return; }
  if(off==SE_DMA_RX_IRQ_EN_SET) { world.rxEnabled|=value; return; }
  if(off==SE_DMA_TX_IRQ_CLR || off==SE_DMA_RX_IRQ_CLR || off==SE_GENI_M_IRQ_CLEAR) {
    const unsigned status=off==SE_DMA_TX_IRQ_CLR ? SE_DMA_TX_IRQ_STAT :
                          off==SE_DMA_RX_IRQ_CLR ? SE_DMA_RX_IRQ_STAT : SE_GENI_M_IRQ_STATUS;
    world.regs[status/4]&=~value;
    if(value==UINT_MAX && off!=SE_GENI_M_IRQ_CLEAR) ++world.clears;
    return;
  }
  if(off==SE_GENI_M_CMD0) {
    assert((world.txEnabled&world.rxEnabled&GENI_DMA_RESET_DONE)!=0);
    assert((world.regs[SE_DMA_TX_IRQ_STAT/4]&GENI_DMA_RESET_DONE)==0);
    assert((world.regs[SE_DMA_RX_IRQ_STAT/4]&GENI_DMA_RESET_DONE)==0);
    ++world.starts; world.started=world.tick; world.active=true;
    world.txDelivered=world.rxDelivered=world.txResetDelivered=world.rxResetDelivered=false;
    world.txResetAt=world.rxResetAt=UINT_MAX;
    if(!world.timeout) world.idleAt=world.started+world.idleDelay;
  }
  if(off==SE_DMA_TX_LEN || off==SE_DMA_RX_LEN) world.wanted=value;
  if(off==SE_GENI_M_CMD_CTRL_REG && (value&GENI_M_CMD_CANCEL)) {
    world.regs[SE_GENI_M_IRQ_STATUS/4]|=GENI_M_CMD_CANCEL_DONE;
    if(world.idleDelay!=UINT_MAX) world.idleAt=world.tick+world.idleDelay;
  }
  if(off==SE_DMA_TX_FSM_RST) {
    assert((world.txEnabled&GENI_DMA_RESET_DONE)!=0); ++world.txResets;
    if(world.txResetDelay!=UINT_MAX) world.txResetAt=world.tick+world.txResetDelay;
  }
  if(off==SE_DMA_RX_FSM_RST) {
    assert((world.rxEnabled&GENI_DMA_RESET_DONE)!=0); ++world.rxResets;
    if(world.rxResetDelay!=UINT_MAX) world.rxResetAt=world.tick+world.rxResetDelay;
  }
  world.regs[off/4]=value;
}
void IODelay(unsigned us) { world.tick+=us; }
uint32_t spiRead(void *,uint32_t off) { return rd(nullptr,off); }
void spiWrite(void *,uint32_t off,uint32_t value) { wr(nullptr,off,value); }
void spiDelay(void *,unsigned us) { IODelay(us); }
bool contextHealthy() { return true; }
bool contextOurs() { return true; }
bool unrouteStream() { ++world.unroutes; return true; }
void planSleep(unsigned) { gDma.sleepUntil=1; }
'''

MAIN = r'''
int main(int argc,char **argv) {
  assert(argc==2); const unsigned mode=std::strtoul(argv[1],nullptr,10);
  gDma.spi.se={nullptr,spiRead,spiWrite,spiDelay};
  gDma.spi.use_dma=1; gDma.spi.poll_limit=4; gDma.spi.cur_bpw=8; gDma.spi.cur_speed_hz=1000000;
  gDma.spi.dma.tx_virt=gDma.tx.va; gDma.spi.dma.rx_virt=gDma.rx.va;
  gDma.spi.dma.tx_phys=0x10000; gDma.spi.dma.rx_phys=0x20000;
  gDma.spi.dma.size=HES_TOUCH_DMA_BYTES;
  world.idleDelay=5;
  if(mode==1) { world.rxAt=3; world.idleDelay=8; }
  if(mode==2 || mode==3 || mode==4 || mode==9 || mode==10 || mode==11) {
    world.timeout=true; world.idleAt=UINT_MAX; world.idleDelay=2;
    world.txResetDelay=3; world.rxResetDelay=7;
  }
  if(mode==3) world.rxResetDelay=UINT_MAX;
  if(mode==4) world.txResetDelay=UINT_MAX;
  if(mode==5) { world.ioError=true; world.idleDelay=0; }
  if(mode==6) gDma.spi.cur_speed_hz=0;
  if(mode==7 || mode==10) world.idleDelay=UINT_MAX;
  if(mode==8) { world.shortRx=true; world.idleDelay=0; }
  if(mode==9) world.rxResetDelay=kSettlePolls;
  // A previous error's latched reset flags cannot satisfy this transaction.
  world.regs[SE_DMA_TX_IRQ_STAT/4]=GENI_DMA_RESET_DONE;
  world.regs[SE_DMA_RX_IRQ_STAT/4]=GENI_DMA_RESET_DONE;
  const int result=transfer(40);
  if(mode<=1) {
    assert(result==0 && gDma.drained && !gDma.halted);
    assert(world.tick==(mode==0 ? 5U:8U));
    assert(world.txResets==0 && world.rxResets==0);
    assert(gDma.settlePolls==5);
  } else if(mode==2 || mode==8 || mode==9 || mode==11) {
    assert(result==-EAGAIN && gDma.drained && !gDma.halted);
    if(mode!=8) {
      assert(world.txResets==1 && world.rxResets==1);
      assert(gDma.settlePolls==(mode==9 ? kSettlePolls:7U));
    }
  } else {
    assert(result==-ENXIO && gDma.halted);
    assert(gDma.drained==(mode==5));
  }
  if(mode==11) {
    assert(transfer(40)==-EAGAIN);
    assert(transfer(40)==-ENXIO && gDma.halted && gDma.drained);
    assert(world.starts==3 && world.txResets==3 && world.rxResets==3);
  }
  if(mode!=6) assert(world.clears==2*world.starts);
  const bool drained=gDma.drained;
  hes_touch_dma_stop();
  assert(!gDma.ready && world.unroutes==(drained ? 1U:0U));
  return 0;
}
'''

class TouchPinnedSpi(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = os.environ.get('HES_QCOM_GENI_SPI_DIR')
        if not folder:
            raise unittest.SkipTest('HES_QCOM_GENI_SPI_DIR not set; pinned upstream checkout required')
        spi = Path(folder)
        expected = {
            'GeniSpi.c': 'e2e2ced0d1788ba0c07c0d4b11585c5aa10c9cada069c136d52e34f02e9aaffb',
            'GeniSpi.h': '0a3687e58b4830f3c87799bae01d724443f1125566e8c15f8e6012b9acfa6aac',
        }
        for name,digest in expected.items():
            if hashlib.sha256((spi/name).read_bytes().replace(b'\r\n',b'\n')).hexdigest()!=digest:
                raise RuntimeError('Pinned SPI source mismatch: '+name)
        cls.tmp = tempfile.TemporaryDirectory(prefix='hes-touch-upstream-')
        cls.addClassCleanup(cls.tmp.cleanup)
        out = Path(cls.tmp.name)
        source = SOURCE.read_text(encoding='utf-8')
        limit = int(re.search(r'constexpr unsigned kSettlePolls\s*=\s*(\d+)U;',source).group(1))
        code = PREFIX+f'constexpr unsigned kSettlePolls={limit}U;\n'
        code += between(source,'bool\nengineIdle()','void\nplanSleep(')
        code += between(source,'int\ntransfer(unsigned bytes)','int\nengineStart(')
        code += between(source,'extern "C" void\nhes_touch_dma_stop(','extern "C" size_t\nhes_touch_dma_format(')
        (out/'test.cpp').write_text(code+MAIN,encoding='utf-8')
        flags = ['-Wall','-Wextra','-Werror',*shlex.split(os.environ.get('HES_TOUCH_DMA_FLAGS','-fsanitize=address,undefined'))]
        includes = ['-I'+str(spi),'-I'+str(ROOT/'package/HesTouch')]
        for name,path in [('spi',spi/'GeniSpi.c'),('proto',ROOT/'package/HesTouch/HesTouchProto.c')]:
            subprocess.run([os.environ.get('CC','gcc'),'-std=c11',*flags,*includes,'-c',str(path),'-o',str(out/(name+'.o'))],check=True)
        cls.exe = out/'test'
        subprocess.run([os.environ.get('CXX','g++'),'-std=c++17',*flags,*includes,str(out/'test.cpp'),
                        str(out/'spi.o'),str(out/'proto.o'),'-o',str(cls.exe)],check=True)

def case(index):
    def run(self):
        result = subprocess.run([str(self.exe),str(index)],text=True,capture_output=True)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
    return run

for index,name in enumerate(('delayed_idle','split_done','delayed_resets','stale_rx_reset',
                             'stale_tx_reset','bus_error','unknown_error','stuck_idle',
                             'short_rx','reset_boundary','cancel_master_stuck','retry_limit')):
    setattr(TouchPinnedSpi,'test_'+name,case(index))

if __name__=='__main__':
    unittest.main()
