# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Run the production IRQ entry with simulated IAR/EOIR and SPI MMIO.

Only the architecture register instructions are replaced. This tests the
actual ArmCpu::interrupt, sleepAcknowledge and LPI registration wrapper, but
does not validate a GIC, an ITS, kernel scheduling or device messages.
"""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
STUBS = r'''
#include "ArmCpuIrq.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>
#include <array>
struct Fault {};
[[noreturn]] static void panic(const char *, ...) { throw Fault{}; }
struct ArmCpuCoreStats { unsigned wakeOpen=0, deviceInterrupts=0; };
static ArmCpuCoreStats gCore[8];
static armcpu_lpi_table gLpi={};
static uint64_t armcpu_spi_unhandled,armcpu_lpi_unhandled,armcpu_timer_interrupts,
  armcpu_ipi_interrupts,armcpu_irq_long_drains;
static uint32_t armcpu_spi_unhandled_id,armcpu_lpi_unhandled_id,armcpu_irq_phase,armcpu_irq_id,
  armcpu_irq_drain_most,armcpu_core_timer[8],armcpu_core_sgi[8];
static bool diagnosePower=false,gSpiIpi=true,gSleepEnabled=false;
static uint32_t gIpiSgi=1,kIpiSpiBase=1008;
static uintptr_t gDist=0x17000000;
static void (*ipi_handler)()=nullptr;
static void timerTaken(ArmCpuCoreStats &,bool) {}
static void wokenBy(ArmCpuCoreStats &,unsigned) {}
static void ipiTaken(ArmCpuCoreStats &,bool) {}
static void rtclock_intr(unsigned) {}
static std::vector<uint64_t> incoming,eois;
static std::vector<uint32_t> spiCalls;
static std::vector<std::array<uintptr_t,3>> writes;
static size_t nextIrq=0;
static uint64_t fakeIar() { assert(nextIrq<incoming.size()); return incoming[nextIrq++]; }
static void fakeEoi(uint64_t id) { eois.push_back(id); }
static bool spiDispatch(uint32_t id) { assert(id<1020); spiCalls.push_back(id); return id==40; }
static void write32(uintptr_t base,unsigned offset,uint32_t value) { writes.push_back({base,offset,value}); }
struct ArmCpu { unsigned logicalId=0; void interrupt(); };
using IOReturn=int;
enum {kIOReturnNotReady=1,kIOReturnNoResources,kIOReturnSuccess,kIOReturnBadArgument,
      kIOReturnExclusiveAccess,kIOReturnError,kIOReturnUnsupported};
static bool locked=false,failLock=false;
struct IOLock {}; static IOLock lock; static uint32_t armcpu_gic_ready=1;
static IOLock *spiRegistrationLock() { return failLock ? nullptr : &lock; }
static void IOLockLock(IOLock *) { assert(!locked); locked=true; }
static void IOLockUnlock(IOLock *) { assert(locked); locked=false; }
'''
MAIN = r'''
static void hit(void *p) { assert(eois.size()==6 || incoming.size()==131); ++*static_cast<unsigned *>(p); }
static void hitLast(void *p) { assert(eois.size()==8); ++*static_cast<unsigned *>(p); }
int main(int argc,char **argv) {
  assert(argc==2); const int mode=atoi(argv[1]); ArmCpu cpu; unsigned calls=0;
  if(mode==0) {
    assert(armcpu_lpi_attach(8192,hit,&calls)==kIOReturnSuccess);
    assert(armcpu_lpi_attach(ARMCPU_INTID_MAX,hitLast,&calls)==kIOReturnSuccess);
    incoming={27,1,0,1008,40,41,8192,9001,ARMCPU_INTID_MAX,1023};
    cpu.interrupt();
    assert(calls==2 && armcpu_lpi_count(8192)==1 && armcpu_lpi_count(ARMCPU_INTID_MAX)==1);
    assert(armcpu_timer_interrupts==1 && armcpu_ipi_interrupts==3);
    assert(gCore[0].deviceInterrupts==5 && spiCalls==std::vector<uint32_t>({40,41}));
    assert(writes.size()==1 && writes[0][0]==gDist && writes[0][1]==0x184 && writes[0][2]==(1U<<9));
    assert(armcpu_spi_unhandled==1 && armcpu_spi_unhandled_id==41);
    assert(armcpu_lpi_unhandled==1 && armcpu_lpi_unhandled_id==9001);
    assert(eois==std::vector<uint64_t>(incoming.begin(),incoming.end()-1));
    assert(!armcpu_irq_phase && armcpu_irq_id==1023 && armcpu_irq_drain_most==9);
  } else if(mode==1) {
    for(uint32_t id=1020;id<=1023;++id) {
      incoming.push_back(id); cpu.interrupt(); assert(eois.empty() && writes.empty() && spiCalls.empty());
    }
  } else if(mode==2 || mode==3 || mode==4) {
    const std::vector<uint32_t> ids= mode==2 ? std::vector<uint32_t>{1056,1119,4096,5119} :
      mode==3 ? std::vector<uint32_t>{1024,1055,1120,4095,5120,8191} : std::vector<uint32_t>{15,26};
    for(auto id:ids) {
      incoming.push_back(id); bool fault=false; try {cpu.interrupt();} catch(Fault &) {fault=true;}
      assert(fault && writes.empty());
    }
    assert(eois.size()==(mode==2 ? ids.size() : 0));
    assert(spiCalls.size()==(mode==4 ? ids.size() : 0));
  } else if(mode==5) {
    incoming={27,40,1020,1021,1022,1023,8192,ARMCPU_INTID_MAX,1056,4096,1024};
    for(unsigned i=0;i<10;++i) { assert(sleepAcknowledge()==incoming[i]); }
    assert(eois==std::vector<uint64_t>({27,40,8192,ARMCPU_INTID_MAX,1056,4096}));
    bool fault=false; try {sleepAcknowledge();} catch(Fault &) {fault=true;}
    assert(fault && armcpu_lpi_unhandled==2 && !armcpu_lpi_route_used(&gLpi));
    assert(spiCalls.empty() && writes.empty());
  } else if(mode==6) {
    assert(armcpu_lpi_attach(8192,hit,&calls)==kIOReturnSuccess);
    incoming.assign(130,8192); incoming.push_back(1023); cpu.interrupt();
    assert(calls==130 && eois.size()==130 && armcpu_irq_long_drains==1 && armcpu_irq_drain_most==130);
    assert(writes.empty() && spiCalls.empty());
  } else if(mode==7) {
    armcpu_gic_ready=0; assert(armcpu_lpi_attach(8192,hit,&calls)==kIOReturnNotReady);
    armcpu_gic_ready=1; gSleepEnabled=true;
    assert(armcpu_lpi_attach(8192,hit,&calls)==kIOReturnUnsupported);
    assert(!armcpu_lpi_route_used(&gLpi)); gSleepEnabled=false;
    failLock=true; assert(armcpu_lpi_attach(8192,hit,&calls)==kIOReturnNoResources);
    failLock=false;
    assert(armcpu_lpi_attach(8191,hit,&calls)==kIOReturnBadArgument);
    assert(armcpu_lpi_attach(8192,nullptr,&calls)==kIOReturnBadArgument);
    for(unsigned i=0;i<ARMCPU_LPI_ROUTES;++i) {assert(armcpu_lpi_attach(8192+i,hit,&calls)==kIOReturnSuccess);}
    assert(armcpu_lpi_attach(8192,hit,nullptr)==kIOReturnExclusiveAccess);
    assert(armcpu_lpi_attach(9000,hit,&calls)==kIOReturnNoResources);
    assert(armcpu_lpi_route_used(&gLpi)==64 && !locked && writes.empty());
  } else {assert(false);}
}
'''


def function(source, signature):
    start = source.index(signature)
    brace = source.index('{', start)
    depth = 1
    end = brace + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]


class ArmCpuIrqTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix='hes-armcpu-irq-')
        cls.addClassCleanup(cls.temp.cleanup)
        path = Path(cls.temp.name)
        src = (ROOT / 'package/BaldurArmCpu/ArmCpu.cpp').read_text()
        code = '\n'.join(function(src, signature) for signature in (
            'static void lpiUnhandled (', 'void ArmCpu::interrupt (',
            'static uint32_t sleepAcknowledge (', 'extern "C" IOReturn armcpu_lpi_attach (',
            'extern "C" uint64_t armcpu_lpi_count ('))
        iar = '__asm__ volatile ("mrs %0, icc_iar1_el1" : "=r" (id));'
        eoi = r'__asm__ volatile ("msr icc_eoir1_el1, %0\n\tisb" :: "r" (id) : "memory");'
        assert code.count(iar) == 2 and code.count(eoi) == 3
        code = code.replace(iar, 'id = fakeIar();').replace(eoi, 'fakeEoi(id);')
        assert '__asm__' not in code
        harness = path / 'entry.cpp'
        harness.write_text(STUBS + code + MAIN)
        compiler = shlex.split(os.environ.get('CXX', 'g++'))
        flags = shlex.split(os.environ.get('HES_IRQ_FLAGS', '-fsanitize=address,undefined -fno-pie -no-pie'))
        common = compiler + ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-pthread',
                             '-I' + str(ROOT / 'package/BaldurArmCpu')] + flags
        module = str(ROOT / 'package/BaldurArmCpu/ArmCpuIrq.cpp')
        cls.entry, cls.routes = path / 'entry', path / 'routes'
        subprocess.run(common + [str(harness), module, '-o', str(cls.entry)], check=True)
        subprocess.run(common + [str(ROOT / 'tests/test_hes_armcpu_irq.cpp'), module, '-o', str(cls.routes)], check=True)

    def test_production_entry(self):
        for mode in range(8):
            subprocess.run([str(self.entry), str(mode)], check=True, timeout=30)
        print('ArmCpu IRQ: eight production entry/EOI/registration cases passed', flush=True)

    def test_classification_and_publication(self):
        subprocess.run([str(self.routes)], check=True, timeout=60)


if __name__ == '__main__':
    unittest.main()
