# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Compile the production touch stream transitions with guarded register substitutes."""
from pathlib import Path
import os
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
#include <cstring>
#include <mutex>
#include "HesTouchProto.h"
#include "HesAppsSmmu.h"
constexpr unsigned kIOMapAnywhere=1,kIOMapInhibitCache=2;
unsigned mode,reads,writes,acquires,releases,s2Reads,failAtWrite;
bool deny,held,removing;
alignas(16384) uint8_t registers[HES_TOUCH_SMMU_SIZE]{};
std::mutex tableLock;
extern "C" bool hes_apps_smmu_acquire(){
    assert(!held);++acquires;if(deny)return false;
    tableLock.lock();held=true;return true;
}
extern "C" void hes_apps_smmu_release(){assert(held);++releases;held=false;tableLock.unlock();}
struct IOMemoryMap { uintptr_t getVirtualAddress(){return reinterpret_cast<uintptr_t>(registers);} };
struct IODeviceMemory {
    static IODeviceMemory *withRange(uint64_t base,uint64_t bytes){
        assert(held && base==HES_TOUCH_SMMU_PA && bytes==HES_TOUCH_SMMU_SIZE);return nullptr;
    }
    IOMemoryMap *map(unsigned){std::abort();}
    void release(){std::abort();}
};
#define OSSafeReleaseNULL(p) do{if(p){(p)->release();(p)=nullptr;}}while(0)
void IODelay(unsigned){assert(held);}
void cacheCleanInval(void *,void *,size_t){assert(held);}
'''

STATE = r'''
struct Pages { alignas(4096) uint8_t storage[kAllocBytes]{};uint8_t *va=storage;uint64_t pa[3]{}; };
struct State {
    IOMemoryMap *smmuMap=nullptr;volatile uint8_t *smmu=registers,*cb=nullptr;
    Pages tables,tx,rx;struct hes_touch_smmu_plan plan{};
    uint32_t oldS2cr=0,smr=0,ttbr0=0,lastFsr=0,lastFar=0;bool routed=false;
} gDma;
hes_touch_smmu_census gCensus;
uint32_t raw(unsigned off){uint32_t v;memcpy(&v,registers+off,4);return v;}
void put(unsigned off,uint32_t v){memcpy(registers+off,&v,4);}
uint32_t rd(volatile uint8_t *base,uint32_t off){
    assert(held && base>=registers && base<registers+sizeof(registers));
    const size_t at=size_t(base-registers)+off;assert(!(at&3) && at<=sizeof(registers)-4);++reads;
    if(mode==6 && at==s2crReg(1) && ++s2Reads==2)put(smrReg(1),0x80000051);
    if(((mode==12 && removing) || mode==14) && base==gDma.cb && off==kCbTlbStatus)return 1;
    return raw(unsigned(at));
}
void wr(volatile uint8_t *base,uint32_t off,uint32_t value){
    assert(held && base>=registers && base<registers+sizeof(registers));
    const size_t at=size_t(base-registers)+off;assert(!(at&3) && at<=sizeof(registers)-4);
    assert((at&0xfff)!=0x618);++writes;
    if(mode==15 && writes==failAtWrite)return;
    if(mode==7 && base==gDma.cb && off==kCbTtbr0Lo)return;
    if(mode==11 && removing && at==smrReg(1) && !value)return;
    put(unsigned(at),value);
}
'''

MAIN = r'''
int main(int argc,char **argv){
    assert(argc==2 || argc==3);mode=unsigned(atoi(argv[1]));
    if(argc==3)failAtWrite=unsigned(atoi(argv[2]));
    put(0x20,0x48000000|4);put(0x24,(2u<<28)|(2u<<16)|6);put(0x28,0x1222);
    put(smrReg(0),0x80000040);put(s2crReg(0),2);put((8+3)*4096,1);
    for(unsigned i=0;i<3;++i){
        gDma.tables.pa[i]=0x90000000+4096*i;
        gDma.tx.pa[i]=0x90010000+4096*i;gDma.rx.pa[i]=0x90020000+4096*i;
    }
    if(mode==1)deny=true;
    if(mode==4)put(0,8);
    if(mode==5)gDma.tables.pa[0]|=1;
    if(mode==8)gDma.smmu=nullptr;
    if(mode==9 || mode==10) {
        HesAppsSmmuGuard owner;assert(owner);hes_apps_smmu_resources r{};
        r.streams[0]=2;r.banks[0]=1u<<4;
        r.asids[mode==9?0:HES_TOUCH_SMMU_ASID/64]=mode==9?8:1ULL<<(HES_TOUCH_SMMU_ASID%64);
        assert(owner.claim(HesAppsSmmuClient::Wifi,r));
        assert(owner.begin(HesAppsSmmuClient::Wifi));
        assert(owner.quarantine(HesAppsSmmuClient::Wifi));
    }
    acquires=releases=0;
    const int rc=smmuStart();assert(!held && acquires==1 && releases==(deny?0:1));
    assert(raw(smrReg(0))==0x80000040 && raw(s2crReg(0))==2 && raw((8+3)*4096)==1);
    if(mode==1){assert(rc==-EBUSY && !reads && !writes);return 0;}
    if(mode==4 || mode==5 || mode==6 || mode==8 || mode==10){assert(rc && !writes && !gDma.routed);return 0;}
    if(mode==7){assert(rc==-EIO && !gDma.routed && raw((8+4)*4096)==0);return 0;}
    if(mode==15 && rc){
        assert(rc==-EIO && !gDma.routed && raw((8+4)*4096)==0);
        HesAppsSmmuGuard owner;HesAppsSmmuClaimState state;
        assert(owner.state(HesAppsSmmuClient::Touch,&state) && state==HesAppsSmmuClaimState::Free);
        return 0;
    }
    if(mode==14){
        assert(rc==-EIO && !gDma.routed);
        HesAppsSmmuGuard owner;HesAppsSmmuClaimState state;
        assert(owner.state(HesAppsSmmuClient::Touch,&state) && state==HesAppsSmmuClaimState::Quarantined);
        return 0;
    }
    if(mode==9){
        assert(!rc && gDma.routed && gDma.plan.stream==2 && gDma.plan.bank==5);
        return 0;
    }
    assert(!rc && gDma.routed && gDma.plan.stream==1 && gDma.plan.bank==4);
    const unsigned beforeReads=reads,beforeWrites=writes;
    if(mode==2)deny=true;
    if(mode==3)put(smrReg(1),0x80000051);
    removing=true;
    const bool removed=unrouteStream();assert(!held && acquires==2);
    if(mode==2 || mode==3 || mode==11 || mode==12){
        assert(!removed && gDma.routed);
        if(mode==2 || mode==3)assert(writes==beforeWrites);
        if(mode==2)assert(reads==beforeReads);
        if(mode==3)assert(raw(smrReg(1))==0x80000051);
    }else{
        assert(removed && !gDma.routed && !raw(smrReg(1)) && !raw((8+4)*4096));
        assert(releases==2);
    }
    {
        deny=false;HesAppsSmmuGuard owner;HesAppsSmmuClaimState state;
        assert(owner.state(HesAppsSmmuClient::Touch,&state));
        assert(state==(removed?HesAppsSmmuClaimState::Free:
            mode==2?HesAppsSmmuClaimState::Active:HesAppsSmmuClaimState::Quarantined));
    }
    puts("Touch SMMU: setup/rollback/removal hold shared owner; refusal and lost ownership preserve routes.");
}
'''


def between(text, start, end):
    at = text.index(start)
    return text[at:text.index(end, at)]


@unittest.skipUnless(os.name == 'posix', 'requires POSIX compiler and sanitizers')
class TouchSmmuOwnerTests(unittest.TestCase):
    def test_production_transitions(self):
        source = SOURCE.read_text()
        constants = between(source, 'constexpr uint32_t kPage ', 'struct Pages {')
        transitions = between(source, 'bool\ntlbInvalidate()', 'bool\nengineIdle()')
        with tempfile.TemporaryDirectory(prefix='hes-touch-smmu-') as temp:
            out = Path(temp)
            (out / 'test.cpp').write_text(PREFIX + constants + STATE + transitions + MAIN)
            flags = ['-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-const-variable',
                     '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                     '-I', str(ROOT / 'package/HesTouch'),
                     '-I', str(ROOT / 'package/BaldurMacos27Services')]
            obj = out / 'proto.o'
            self.run_command([*shlex.split(os.environ.get('CC', 'gcc')), '-std=c11', *flags,
                              '-c', str(ROOT / 'package/HesTouch/HesTouchProto.c'), '-o', str(obj)])
            exe = out / 'test'
            self.run_command([*shlex.split(os.environ.get('CXX', 'g++')), '-std=c++17', *flags,
                              '-pthread', str(out / 'test.cpp'), str(obj),
                              str(ROOT / 'package/BaldurMacos27Services/HesAppsSmmuClaims.cpp'),
                              '-o', str(exe)])
            for mode in (*range(13),14):
                with self.subTest(mode=mode):
                    self.run_command([str(exe), str(mode)])
            for failure in range(1,18):
                with self.subTest(write_loss=failure):
                    self.run_command([str(exe),'15',str(failure)])

    def run_command(self, command):
        result = subprocess.run(command, capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()
