# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Fault-inject the production DMA completion and release paths.

The real transfer/settle/stop functions are compiled with simulated register
timing. This verifies software ordering, not real hardware quiescence.
"""
from pathlib import Path
import os
import re
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'package/HesTouch/HesTouchDma.cpp'

PREFIX = r'''
#include <cassert>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <climits>
#include <cstring>
#include "HesTouchProto.h"
constexpr uint32_t SE_GENI_STATUS=0x40, GENI_STATUS_M_ACTIVE=1;
constexpr uint32_t SE_DMA_TX_IRQ_STAT=0xc40, SE_DMA_RX_IRQ_STAT=0xd40;
constexpr uint32_t SE_DMA_TX_IRQ_EN_SET=0xc4c, SE_DMA_RX_IRQ_EN_SET=0xd4c;
constexpr uint32_t GENI_DMA_RESET_DONE=8;
constexpr int GENI_ERR_TIMEOUT=-110, GENI_ERR_IO=-5;
struct geni_spi { unsigned last_rx_in=0, snap_irq=0; };
struct Buffer { uint8_t storage[HES_TOUCH_DMA_BYTES]{}; uint8_t *va=storage; };
struct State {
  bool ready=true, halted=false, drained=true, routed=true;
  const char *phase="on"; volatile uint8_t *engine=nullptr;
  Buffer tx, rx; geni_spi spi; uint64_t sleepUntil=0;
  unsigned faultStreak=0, transfers=0, recovered=0;
  unsigned lastWanted=0, lastMoved=0, lastFsr=0, lastFar=0;
  unsigned settlePolls=0, lastEngineStatus=0, lastTxReset=0, lastRxReset=0;
  int lastRc=0;
} gDma;
struct World {
  unsigned tick=0, idleAt=0, txAt=0, rxAt=0, starts=0, unroutes=0, reads=0;
  unsigned moved=40, startedTick=0, writes=0, txEnabled=0, rxEnabled=0;
  int rc=0; bool context=true, contextAfter=true, ours=true, loseOwner=false, allowUnroute=true;
} world;
uint32_t rd(volatile uint8_t *, uint32_t reg) {
  ++world.reads;
  const unsigned elapsed=world.tick-world.startedTick;
  if(reg==SE_GENI_STATUS) return elapsed>=world.idleAt ? 0 : GENI_STATUS_M_ACTIVE;
  if(reg==SE_DMA_TX_IRQ_STAT) return elapsed>=world.txAt ? GENI_DMA_RESET_DONE : 0;
  if(reg==SE_DMA_RX_IRQ_STAT) return elapsed>=world.rxAt ? GENI_DMA_RESET_DONE : 0;
  std::abort();
}
void wr(volatile uint8_t *,uint32_t reg,uint32_t value) {
  ++world.writes;
  if(reg==SE_DMA_TX_IRQ_EN_SET) { world.txEnabled|=value; return; }
  if(reg==SE_DMA_RX_IRQ_EN_SET) { world.rxEnabled|=value; return; }
  std::abort();
}
void IODelay(unsigned us) { world.tick+=us; }
bool contextHealthy() { return world.starts ? world.contextAfter : world.context; }
bool contextOurs() { return world.ours; }
bool unrouteStream() {
  if(!world.allowUnroute)return false;
  ++world.unroutes;gDma.routed=false;return true;
}
void planSleep(unsigned) { gDma.sleepUntil=1; }
int geni_spi_transfer(geni_spi *s,const uint8_t *,uint8_t *,size_t,int) {
  ++world.starts; world.startedTick=world.tick; s->last_rx_in=world.moved;
  if(world.loseOwner) world.ours=false;
  return world.rc;
}
'''

MAIN = r'''
int main(int argc,char **argv) {
  assert(argc==2); const unsigned mode=std::strtoul(argv[1],nullptr,10);
  if(mode==0) world.idleAt=5;
  if(mode==1) world.idleAt=kSettlePolls;
  if(mode==2) world.idleAt=UINT_MAX;
  if(mode>=3 && mode<=8) { world.rc=GENI_ERR_TIMEOUT; world.moved=0; }
  if(mode==3) { world.txAt=10; world.rxAt=20; world.idleAt=3; }
  if(mode==4) world.rxAt=UINT_MAX;
  if(mode==5) world.txAt=UINT_MAX;
  if(mode==6) world.idleAt=UINT_MAX;
  if(mode==7) world.context=false;
  if(mode==9 || mode==10) world.rc=GENI_ERR_IO;
  if(mode==10) world.rxAt=UINT_MAX;
  if(mode==11) world.moved=39;
  if(mode==12) {
    assert(transfer(0)==-EINVAL); assert(transfer(HES_TOUCH_DMA_BYTES+1)==-EINVAL);
    assert(world.starts==0 && world.reads==0); return 0;
  }
  if(mode==13) {
    gDma.halted=true; assert(transfer(40)==-ENXIO);
    assert(world.starts==0 && world.reads==0); return 0;
  }
  if(mode==14) world.rc=-22;
  if(mode==16) world.contextAfter=false;
  if(mode==17) { world.contextAfter=false; world.loseOwner=true; }
  if(mode==18) {
    gDma.ready=false; assert(transfer(40)==-ENXIO);
    assert(world.starts==0 && world.reads==0 && world.writes==0); return 0;
  }
  if(mode>=19 && mode<=22) {
    if(mode==19) gDma.ready=false;
    if(mode==20) gDma.drained=false;
    if(mode==21) world.ours=false;
    if(mode==22) world.idleAt=UINT_MAX;
    hes_touch_dma_stop();
    assert(!gDma.ready && world.unroutes==0 && world.writes==0); return 0;
  }
  if(mode==23 || mode==27) {
    world.rc=GENI_ERR_TIMEOUT; world.moved=0;
    if(mode==23) world.rxAt=kSettlePolls;
    if(mode==27) world.idleAt=kSettlePolls;
  }
  if(mode==24 || mode==26) {
    if(mode==26) {
      world.idleAt=UINT_MAX; assert(transfer(40)==-ENXIO);
    } else gDma.halted=true;
    uint8_t before[HES_TOUCH_DMA_BYTES], mailbox[HES_TOUCH_MAILBOX_BYTES]{};
    std::memcpy(before,gDma.tx.va,sizeof(before));
    const uint8_t *payload=nullptr; const unsigned starts=world.starts;
    assert(hes_touch_dma_read(0x10000U,10,&payload)!=0 && payload==nullptr);
    assert(hes_touch_dma_write(0x10000U,mailbox)!=0);
    assert(std::memcmp(before,gDma.tx.va,sizeof(before))==0);
    assert(world.starts==starts); return 0;
  }
  if(mode==25) {
    const uint8_t *payload=nullptr; world.moved=10+HES_TOUCH_READ_OVERHEAD;
    assert(hes_touch_dma_read(0x10000U,10,&payload)==0);
    assert(payload==gDma.rx.va+HES_TOUCH_READ_OVERHEAD);
    uint8_t mailbox[HES_TOUCH_MAILBOX_BYTES]{};
    world.moved=hes_touch_build_write(gDma.tx.va,HES_TOUCH_DMA_BYTES,0x10000U,mailbox);
    assert(hes_touch_dma_write(0x10000U,mailbox)==0 && world.starts==2); return 0;
  }
  if(mode==28) world.moved=41;
  if(mode==29) {
    world.moved=39; assert(transfer(40)==-EAGAIN && gDma.faultStreak==1);
    world.moved=40; assert(transfer(40)==0 && gDma.faultStreak==0);
    assert(gDma.recovered==1 && !gDma.halted && gDma.drained); return 0;
  }
  if(mode==30) {
    world.allowUnroute=false;hes_touch_dma_stop();
    assert(!gDma.ready && gDma.halted && gDma.routed && !world.unroutes);
    assert(!strcmp(gDma.phase,"smmu-owner"));return 0;
  }
  const int rc=transfer(40);
  if(mode==0 || mode==1 || mode==15) {
    assert(rc==0 && !gDma.halted && gDma.drained && gDma.transfers==1);
    assert(world.tick==world.idleAt);
  } else if(mode==3 || mode==8 || mode==11 || mode==23 || mode==27) {
    assert(rc==-EAGAIN && !gDma.halted && gDma.drained);
    if(mode==3) assert(world.tick==20);
    if(mode==23 || mode==27) assert(world.tick==kSettlePolls);
    assert(gDma.recovered==1 && gDma.faultStreak==1);
    assert(transfer(40)==-EAGAIN);
    assert(transfer(40)==-ENXIO && gDma.halted);
  } else {
    assert(rc==-ENXIO && gDma.halted);
    if(mode==2 || mode==4 || mode==5 || mode==6 || mode==10) {
      assert(!gDma.drained && world.tick==kSettlePolls);
    }
    if(mode==14) assert(!gDma.drained);
  }
  const unsigned starts=world.starts;
  if(gDma.halted) assert(transfer(40)==-ENXIO && world.starts==starts);
  const bool mayUnroute=gDma.drained && world.ours && world.tick-world.startedTick>=world.idleAt;
  hes_touch_dma_stop();
  assert(!gDma.ready && world.unroutes==(mayUnroute ? 1U : 0U));
  return 0;
}
'''

def between(text, start, end):
    first = text.index(start)
    return text[first:text.index(end, first)]

class TouchDmaCompletion(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='hes-touch-dma-')
        cls.addClassCleanup(cls.tmp.cleanup)
        folder = Path(cls.tmp.name)
        text = SOURCE.read_text(encoding='utf-8')
        # A fallback allows the new failure fixtures to run against the old
        # production path and demonstrate the ordering regressions.
        found = re.search(r'constexpr unsigned kSettlePolls\s*=\s*(\d+)U;', text)
        limit = int(found.group(1)) if found else 1000
        code = PREFIX + f'constexpr unsigned kSettlePolls={limit}U;\n'
        code += between(text, 'bool\nengineIdle()', 'void\nplanSleep(')
        code += between(text, 'int\ntransfer(unsigned bytes)', 'int\nengineStart(')
        code += between(text, 'extern "C" int\nhes_touch_dma_read(', 'extern "C" bool\nhes_touch_dma_halted(')
        code += between(text, 'extern "C" void\nhes_touch_dma_stop(', 'extern "C" size_t\nhes_touch_dma_format(')
        (folder / 'test.cpp').write_text(code + MAIN, encoding='utf-8')
        flags = shlex.split(os.environ.get('HES_TOUCH_DMA_FLAGS', '-fsanitize=address,undefined'))
        cls.exe = folder / 'test'
        subprocess.run([os.environ.get('CC', 'gcc'), '-std=c11', '-Wall', '-Wextra', '-Werror',
                        *flags, '-I'+str(ROOT/'package/HesTouch'), '-c',
                        str(ROOT/'package/HesTouch/HesTouchProto.c'), '-o', str(folder/'proto.o')], check=True)
        subprocess.run([os.environ.get('CXX', 'g++'), '-std=c++17', '-Wall', '-Wextra', '-Werror',
                        *flags, '-I'+str(ROOT/'package/HesTouch'), str(folder/'test.cpp'),
                        str(folder/'proto.o'), '-o', str(cls.exe)], check=True)

def case(mode):
    def run(self):
        result = subprocess.run([str(self.exe), str(mode)], text=True, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
    return run

CASES = (
    'delayed_master', 'master_at_deadline', 'stuck_master', 'delayed_resets',
    'missing_rx_reset', 'missing_tx_reset', 'reset_master_stuck', 'lost_context_before',
    'timeout_retry_limit', 'bus_error', 'bus_error_missing_reset', 'short_rx_retry_limit',
    'invalid_length', 'halted', 'unknown_error', 'immediate_success',
    'lost_context_after', 'lost_owner_after', 'not_ready', 'stop_not_ready',
    'stop_undrained', 'stop_foreign_context', 'stop_active_master', 'reset_at_deadline',
    'halted_buffer_immutable', 'read_write_success', 'undrained_buffer_immutable',
    'reset_master_at_deadline', 'excess_rx', 'good_clears_fault_streak', 'stop_owner_refuses',
)
for index, name in enumerate(CASES):
    setattr(TouchDmaCompletion, 'test_' + name, case(index))

if __name__ == '__main__':
    unittest.main()
