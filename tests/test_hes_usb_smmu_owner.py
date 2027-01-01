# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Run actual USB context installation against guarded register/IOKit substitutes."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

HARNESS = r'''
#include "HesAppsSmmu.h"
#include "HesUsbHostProto.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
unsigned mode,reads,writes,acquires,releases,writeIndex,failIndex;
bool locked;
std::mutex mutex;
extern "C" bool hes_apps_smmu_acquire(){
    ++acquires;if(mode==2)return false;mutex.lock();assert(!locked);locked=true;return true;
}
extern "C" void hes_apps_smmu_release(){assert(locked);++releases;locked=false;mutex.unlock();}
using IOByteCount=uint64_t;
using IOOptionBits=unsigned;
constexpr unsigned kIODirectionInOut=1,kIOMemoryPhysicallyContiguous=2,kIOReturnSuccess=0,kIOMemoryMapperNone=4;
struct IOBufferMemoryDescriptor {
    alignas(16384) uint8_t bytes[16384]{};
    static IOBufferMemoryDescriptor *withOptions(unsigned flags,unsigned size,unsigned alignment){
        assert(locked && flags==3 && size==16384 && alignment==16384);
        return mode==3?nullptr:new IOBufferMemoryDescriptor;
    }
    int prepare(unsigned flags){assert(locked && flags==1);return 0;}
    void *getBytesNoCopy(){assert(locked);return bytes;}
    uint64_t getPhysicalSegment(unsigned off,IOByteCount *span,unsigned mapper){
        assert(locked && !off && mapper==4);*span=16384;return 0x90000000;
    }
    void release(){delete this;}
};
#define OSSafeReleaseNULL(p) do{if(p){(p)->release();(p)=nullptr;}}while(0)
alignas(16384) uint8_t regs[HES_USB_SMMU_BYTES]{};
struct Window {} gHostSmmu;
IOBufferMemoryDescriptor *gSmmuL1Table;
uint32_t gSmmuInfo;
bool mapWindow(Window &,uint64_t base,uint64_t bytes,bool write){
    assert(locked && base==HES_USB_SMMU_BASE && bytes==HES_USB_SMMU_BYTES && write);return mode!=1;
}
uint32_t raw(unsigned off){assert(off<=sizeof(regs)-4 && !(off&3));uint32_t v;memcpy(&v,regs+off,4);return v;}
void put(unsigned off,uint32_t v){assert(off<=sizeof(regs)-4 && !(off&3));memcpy(regs+off,&v,4);}
uint32_t read32(const Window *,uint32_t off){
    assert(locked);++reads;
    if(mode==4 && (off&4095)==0x7f4 && off>=0x10000)return 1;
    return raw(off);
}
void write32(Window *,uint32_t off,uint32_t v){
    assert(locked && (off&4095)!=0x618);++writes;++writeIndex;
    if(mode==6 && writeIndex==failIndex)return;
    if(mode==7 && writeIndex>=failIndex)return;
    put(off,v);
}
void waitBits(const Window &w,uint32_t off,uint32_t mask,uint32_t want,unsigned ms){
    assert(&w==&gHostSmmu && locked && mask==1 && want==0 && ms==10);
    for(unsigned i=0;i<1000;++i)if(!(read32(&w,off)&mask))return;
}
'''

MAIN = r'''
int main(int argc,char **argv){
    assert(argc==3);mode=unsigned(atoi(argv[1]));failIndex=unsigned(atoi(argv[2]));
    put(0x20,0x48000008);put(0x24,0x30010008);put(0x28,0x1222);
    put(0x800,0x800000a3);put(0xc00,1);put(17*4096,1);
    if(mode==5 || mode==8){
        HesAppsSmmuGuard g;assert(g);hes_apps_smmu_resources r{};
        r.streams[0]=2;r.banks[0]=1u<<5;r.asids[0]=mode==8?1:8;
        assert(g.claim(HesAppsSmmuClient::Wifi,r) && g.begin(HesAppsSmmuClient::Wifi));
        assert(g.quarantine(HesAppsSmmuClient::Wifi));
    }
    acquires=releases=0;
    const bool ok=setupCoherentSmmu();assert(!locked && acquires==1 && releases==(mode==2?0:1));
    assert(raw(0x800)==0x800000a3 && raw(0xc00)==1 && raw(17*4096)==1);
    if(mode==1 || mode==2 || mode==3 || mode==8){assert(!ok && !writes);}
    else if(mode==4){assert(!ok && writes==13 && raw(21*4096)==0);}
    else if(mode==6 || mode==7){
        // Dropping a setup word already equal to zero can be harmless.
        // An active grant requires all final registers to match.
        if(ok)assert(raw(21*4096)==0x1027 && raw(0x804)==0x80000040);
    }else{
        assert(ok);
        const unsigned slot=mode==5?2:1,bank=mode==5?4:5;
        assert((gSmmuInfo&65535)==slot && (gSmmuInfo>>16)==bank);
        assert(raw(0x800+4*slot)==0x80000040 && raw(0xc00+4*slot)==bank);
    }
    if(mode!=2){
        HesAppsSmmuGuard g;HesAppsSmmuClaimState state;
        assert(g.state(HesAppsSmmuClient::Usb,&state));
        assert(state==(ok?HesAppsSmmuClaimState::Active:
            writes?HesAppsSmmuClaimState::Quarantined:HesAppsSmmuClaimState::Free));
    }
    if(writes){
        const unsigned oldReads=reads,oldWrites=writes;
        assert(!setupCoherentSmmu() && reads==oldReads && writes==oldWrites);
    }
    if(gSmmuL1Table)delete gSmmuL1Table;
    puts("USB SMMU owner scenario passed.");
}
'''


@unittest.skipUnless(os.name == 'posix', 'requires POSIX compiler and sanitizers')
class UsbSmmuOwnerTests(unittest.TestCase):
    def test_production_install_and_retained_claims(self):
        root = Path(__file__).resolve().parents[1]
        source = (root / 'package/HesUsbHost/HesUsbHostBoard.cpp').read_text()
        at = source.index('bool setupCoherentSmmu()')
        body = source[at:source.index('\n}\n', at) + 3]
        with tempfile.TemporaryDirectory(prefix='hes-usb-smmu-') as temp:
            out = Path(temp)
            (out / 'test.cpp').write_text(HARNESS + body + MAIN)
            flags = ['-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                     '-fno-omit-frame-pointer', '-I', str(root / 'package/HesUsbHost'),
                     '-I', str(root / 'package/BaldurMacos27Services')]
            obj = out / 'proto.o'
            self.run_command([*shlex.split(os.environ.get('CC', 'gcc')), '-std=c11', *flags,
                              '-c', str(root / 'package/HesUsbHost/HesUsbHostProto.c'), '-o', str(obj)])
            exe = out / 'test'
            self.run_command([*shlex.split(os.environ.get('CXX', 'g++')), '-std=c++17', *flags,
                              '-pthread', str(out / 'test.cpp'), str(obj),
                              str(root / 'package/BaldurMacos27Services/HesAppsSmmuClaims.cpp'), '-o', str(exe)])
            cases = [(n, 0) for n in (0, 1, 2, 3, 4, 5, 8)]
            cases += [(mode, n) for mode in (6, 7) for n in range(1, 18)]
            for mode, failure in cases:
                with self.subTest(mode=mode, failure=failure):
                    self.run_command([str(exe), str(mode), str(failure)])
            if self._outcome.success:
                print('USB SMMU owner: 41 real-function installation, write-loss and retained-claim scenarios passed.')

    def run_command(self, command):
        result = subprocess.run(command, capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()
