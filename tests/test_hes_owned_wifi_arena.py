# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Fault-inject the production IOKit allocation adapter on a POSIX host.

This checks allocation/lifetime logic with substitutes; it does not validate
IOKit, hardware ownership, physical contiguity, cache attributes or DMA.
"""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

COMMON = r'''
#pragma once
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
using IOOptionBits = unsigned long;
using IOByteCount = size_t;
constexpr IOOptionBits kIODirectionInOut=1, kIOMemoryMapperNone=2;
constexpr IOOptionBits kIOMemoryPhysicallyContiguous=4, kIOMapWriteCombineCache=0x400;
constexpr int kIOReturnSuccess=0;
constexpr void *kernel_task=nullptr;
inline unsigned mode, attempts, alive, prepared, completed, metadata, locks;
inline bool reentered;
bool hes_wifi_owned_init();
struct IOLock { std::mutex mutex; };
inline IOLock *IOLockAlloc() {
    if(mode==21 && !reentered) {
        reentered=true; assert(!hes_wifi_owned_init()); assert(!attempts);
    }
    if(mode==1) return nullptr;
    ++locks; return new IOLock;
}
inline void IOLockFree(IOLock *p) { assert(locks); --locks; delete p; }
inline void IOLockLock(IOLock *p) { p->mutex.lock(); }
inline void IOLockUnlock(IOLock *p) { p->mutex.unlock(); }
inline void *IOMalloc(size_t bytes) {
    if(mode==2) return nullptr;
    auto *p=malloc(bytes); assert(p); ++metadata; return p;
}
inline void IOFree(void *p,size_t) { assert(p && metadata); --metadata; free(p); }
struct IOBufferMemoryDescriptor {
    void *p; size_t n; unsigned at; bool isPrepared=false;
    static IOBufferMemoryDescriptor *inTaskWithPhysicalMask(void *task,IOOptionBits flags,
                                                          size_t bytes,uint64_t mask) {
        assert(task==kernel_task);
        assert(flags==(kIODirectionInOut|kIOMemoryMapperNone|kIOMemoryPhysicallyContiguous|
                       kIOMapWriteCombineCache));
        assert(mask==UINT64_C(0x000000fffffff000));
        const unsigned at=++attempts;
        assert(at<=2);
        assert(bytes==(at==1 ? size_t(128u<<20) : size_t(66*4096)));
        if((mode==3 && at==1) || (mode==12 && at==2)) return nullptr;
        void *p=aligned_alloc(4096,bytes); assert(p);
        ++alive; return new IOBufferMemoryDescriptor{p,bytes,at};
    }
    int prepare() {
        if((mode==4 && at==1) || (mode==13 && at==2)) return 1;
        assert(!isPrepared); isPrepared=true; ++prepared; return 0;
    }
    void complete() { assert(isPrepared); isPrepared=false; ++completed; }
    void release() { assert(!isPrepared && alive); --alive; free(p); delete this; }
    void *getBytesNoCopy() {
        if((mode==8 && at==1) || (mode==17 && at==2)) return nullptr;
        return static_cast<uint8_t *>(p)+(((mode==9 && at==1)||(mode==18 && at==2))?1:0);
    }
    size_t getLength() { return n-(((mode==10 && at==1)||(mode==19 && at==2))?1:0); }
    uint64_t getPhysicalSegment(unsigned off,IOByteCount *length,IOOptionBits flags) {
        assert(!off && flags==kIOMemoryMapperNone && isPrepared);
        *length=n-(((mode==7 && at==1)||(mode==16 && at==2))?1:0);
        if(mode==5 && at==1) return 0;
        if((mode==11 && at==1)||(mode==20 && at==2)) return (UINT64_C(1)<<40)-4096;
        uint64_t physical=(at==1 || mode==14)?UINT64_C(0x400000000):UINT64_C(0x200000000);
        if((mode==6 && at==1)||(mode==15 && at==2)) ++physical;
        return physical;
    }
};
#define OSSafeReleaseNULL(p) do { if(p) { (p)->release(); (p)=nullptr; } } while(0)
'''

HARNESS = r'''
#include "common.h"
#include "HesOwnedWifiArena.cpp"
#include <thread>
#include <vector>
#include <cstdio>
int main(int argc,char **argv) {
    assert(argc==2); mode=unsigned(atoi(argv[1]));
    HesOwnedWifiView view{}; view.bytes=123;
    assert(!hes_wifi_owned_view(&view) && view.bytes==123);
    uint64_t bus=0x1234;
    assert(!hes_wifi_owned_alloc(4096,&bus) && bus==0x1234);
    assert(!hes_wifi_owned_map(reinterpret_cast<void *>(4096),1));
    assert(!hes_wifi_owned_sync(0x98001000,1));
    hes_wifi_owned_free(reinterpret_cast<void *>(4096));
    if(mode>0 && mode<21) {
        assert(!hes_wifi_owned_init());
        assert(!alive && !metadata && !locks && completed==prepared);
        assert(!hes_wifi_owned_view(&view) && view.bytes==123);
        // Failure must leave the adapter reusable, without a partial publish.
        mode=0; attempts=prepared=completed=0;
    }
    assert(hes_wifi_owned_init());
    assert(alive==2 && metadata==1 && locks==1 && prepared==2 && !completed);
    assert(hes_wifi_owned_init() && attempts==2);
    assert(hes_wifi_owned_view(&view));
    assert(view.base && view.physical==UINT64_C(0x400000000));
    assert(view.iova==0x98000000 && view.ttbr0==UINT64_C(0x200000000));
    assert(view.bytes==(128u<<20) && view.tableBytes==66*4096 && view.used==4096);
    for(size_t i=0;i<view.bytes;++i) assert(view.base[i]==0);
    assert(!hes_wifi_owned_view(nullptr));
    assert(!hes_wifi_owned_map(view.base,1)); // MSI sink is never data.
    assert(!hes_wifi_owned_sync(view.iova,1));
    bus=0x1234;
    assert(!hes_wifi_owned_alloc(0,&bus) && bus==0x1234);
    assert(!hes_wifi_owned_alloc(SIZE_MAX,&bus) && bus==0x1234);
    assert(!hes_wifi_owned_alloc(4096,nullptr));
    auto *p=static_cast<uint8_t *>(hes_wifi_owned_alloc(5000,&bus));
    assert(p && !(bus&8191) && bus!=view.physical+size_t(p-view.base));
    assert(hes_wifi_owned_map(p,8192)==bus);
    assert(hes_wifi_owned_map(p+4096,4096)==bus+4096);
    assert(!hes_wifi_owned_map(p,8193) && !hes_wifi_owned_map(p+8192,1));
    assert(!hes_wifi_owned_map(view.base+view.bytes,1));
    assert(!hes_wifi_owned_sync(bus,8193) && !hes_wifi_owned_sync(bus,0));
    assert(!hes_wifi_owned_sync(UINT64_MAX,SIZE_MAX));
    assert(hes_wifi_owned_sync(bus,8192));
    memset(p,0xa5,8192);
    hes_wifi_owned_free(p+1); assert(hes_wifi_owned_map(p,8192)==bus);
    hes_wifi_owned_free(p); hes_wifi_owned_free(p);
    assert(!hes_wifi_owned_map(p,1) && !hes_wifi_owned_sync(bus,1));
    uint64_t same=0;
    auto *q=static_cast<uint8_t *>(hes_wifi_owned_alloc(5000,&same));
    assert(q==p && same==bus);
    for(unsigned i=0;i<8192;++i) assert(!q[i]);
    hes_wifi_owned_free(q);
    std::vector<std::thread> workers;
    for(unsigned t=0;t<4;++t) workers.emplace_back([] {
        for(unsigned i=1;i<=256;++i) {
            uint64_t dma=0; const size_t n=1+(i*257)%65536;
            void *allocation=hes_wifi_owned_alloc(n,&dma); assert(allocation);
            assert(hes_wifi_owned_map(allocation,n)==dma);
            assert(hes_wifi_owned_sync(dma,n));
            memset(allocation,0x5a,n); hes_wifi_owned_free(allocation);
        }
    });
    for(auto &worker:workers) worker.join();
    assert(hes_wifi_owned_view(&view) && view.used==4096 && view.peak>=12288);
    // Published backing remains pinned even when all data allocations retire.
    assert(alive==2 && metadata==1 && locks==1 && !completed);
    puts("Owned Wi-Fi adapter lifetime, fault cleanup, bounds, pinning and concurrency passed.");
}
'''

CLAIM_HARNESS = r'''
#include "common.h"
#include "HesOwnedWifiArena.cpp"
#include "HesWcn7850SmmuClaim.h"
#include <cstdio>
uint32_t words[HES_WCN_SMMU_SIZE/4];
hes_wcn_smmu_census workspace;
unsigned reads;
bool readSmmu(void *,uint64_t pa,uint32_t *value) {
    assert(pa>=HES_WCN_SMMU_BASE && !(pa&3));
    const uint64_t off=pa-HES_WCN_SMMU_BASE;
    assert(off<=HES_WCN_SMMU_SIZE-4);++reads;*value=words[off/4];return true;
}
bool writeSmmu(void *,uint64_t,uint32_t) {
    assert(!"claim must not write hardware");return false;
}
const hes_wcn_pcie_io io{nullptr,readSmmu,writeSmmu};
using Client=HesAppsSmmuClient;
using State=HesAppsSmmuClaimState;
int main(int argc,char **argv) {
    assert(argc==2);const unsigned scenario=unsigned(atoi(argv[1]));
    words[0x20/4]=0x48000008;words[0x24/4]=0x30010008;words[0x28/4]=0x1222;
    hes_wcn_smmu_plan plan;memset(&plan,0xa5,sizeof(plan));const auto unchanged=plan;
    {
        HesAppsSmmuGuard guard;assert(guard);
        // The bridge never initializes/allocates an arena while holding the
        // hardware guard. An absent arena leaves the registry and output intact.
        assert(!hes_wcn_smmu_claim(guard,&io,&workspace,&plan));
        State state;assert(guard.state(Client::Wifi,&state) && state==State::Free);
        assert(!reads && !attempts && !memcmp(&plan,&unchanged,sizeof(plan)));
    }
    const unsigned sharedLocks=locks;assert(sharedLocks==1);
    if(scenario==1 || scenario==2) {
        mode=scenario==1?3:12;
        assert(!hes_wifi_owned_init());
        assert(!alive && !metadata && locks==sharedLocks && completed==prepared);
        {
            HesAppsSmmuGuard guard;assert(guard);
            assert(!hes_wcn_smmu_claim(guard,&io,&workspace,&plan));
            assert(!reads && !memcmp(&plan,&unchanged,sizeof(plan)));
        }
        mode=0;attempts=prepared=completed=0;
    }
    assert(hes_wifi_owned_init());
    HesOwnedWifiView view{};assert(hes_wifi_owned_view(&view));
    assert(alive==2 && prepared==2 && !completed && locks==sharedLocks+1);
    {
        HesAppsSmmuGuard guard;assert(guard);
        if(scenario==3) {
            hes_apps_smmu_resources held{};held.streams[0]=held.streams[1]=~0ULL;
            held.banks[0]=1;held.asids[0]=8;assert(guard.claim(Client::Touch,held));
            assert(!hes_wcn_smmu_claim(guard,&io,&workspace,&plan));
            assert(!memcmp(&plan,&unchanged,sizeof(plan)));
            assert(guard.cancel(Client::Touch));
        }
        assert(hes_wcn_smmu_claim(guard,&io,&workspace,&plan));
        assert(plan.reservation.context.ttbr0==view.ttbr0);
        // Use the allocator's actual tables, not a fabricated aligned address.
        assert(view.ttbr0==arena.map.ttbr0 && view.ttbr0!=view.physical);
    }
    uint64_t dma=0;void *p=hes_wifi_owned_alloc(4096,&dma);assert(p);
    assert(hes_wifi_owned_map(p,4096)==dma && hes_wifi_owned_sync(dma,4096));
    hes_wifi_owned_free(p);
    {
        HesAppsSmmuGuard guard;assert(guard);State state;
        assert(guard.state(Client::Wifi,&state) && state==State::Claimed);
        const auto before=reads;assert(!hes_wcn_smmu_claim(guard,&io,&workspace,&plan));
        assert(reads==before && guard.begin(Client::Wifi));
        assert(guard.quarantine(Client::Wifi));
        assert(!guard.retire(Client::Wifi) && !guard.cancel(Client::Wifi));
    }
    HesOwnedWifiView after{};assert(hes_wifi_owned_view(&after));
    assert(after.base==view.base && after.ttbr0==view.ttbr0 && after.used==4096);
    assert(alive==2 && prepared==2 && !completed);
    puts("Owned Wi-Fi arena to shared SMMU claim: actual tables, allocation refusal and retained lifetime passed (no device writes).");
}
'''


@unittest.skipUnless(os.name == 'posix', 'requires POSIX compiler and sanitizers')
class OwnedWifiArenaTests(unittest.TestCase):
    def test_production_arena_to_retained_smmu_claim(self):
        root = Path(__file__).resolve().parents[1]
        radio = root / 'package/HesWireless'
        shared = root / 'package/BaldurMacos27Services'
        with tempfile.TemporaryDirectory(prefix='hes-owned-claim-') as temp:
            out = Path(temp)
            (out / 'IOKit').mkdir()
            (out / 'common.h').write_text(COMMON)
            for header in ('IOBufferMemoryDescriptor.h', 'IOLib.h', 'IOLocks.h'):
                (out / 'IOKit' / header).write_text('#include "common.h"\n')
            (out / 'test.cpp').write_text(CLAIM_HARNESS)
            flags = ['-O1', '-g', '-Wall', '-Wextra', '-Werror', '-pthread',
                     '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                     '-I', str(out), '-I', str(radio), '-I', str(shared)]
            objects = []
            for unit in ('SmmuPlan', 'StageProto', 'Proto', 'Fw', 'BtFw', 'Qmi', 'BtUart'):
                obj = out / (unit + '.o')
                result = subprocess.run([*shlex.split(os.environ.get('CC', 'gcc')),
                    '-std=c11', *flags, '-c', str(radio / ('HesWcn7850' + unit + '.c')),
                    '-o', str(obj)], capture_output=True, text=True, timeout=30)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                objects.append(str(obj))
            exe = out / 'test'
            result = subprocess.run([*shlex.split(os.environ.get('CXX', 'g++')),
                '-std=c++17', *flags, str(out / 'test.cpp'), *objects,
                str(shared / 'HesAppsSmmu.cpp'), str(shared / 'HesAppsSmmuClaims.cpp'),
                str(radio / 'HesWcn7850SmmuClaim.cpp'), '-o', str(exe)],
                capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            for mode in range(4):
                with self.subTest(mode=mode):
                    result = subprocess.run([str(exe), str(mode)],
                        capture_output=True, text=True, timeout=30)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_production_allocation_lifetime(self):
        root = Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory(prefix='hes-owned-wifi-') as temp:
            out = Path(temp)
            (out / 'IOKit').mkdir()
            (out / 'common.h').write_text(COMMON)
            for header in ('IOBufferMemoryDescriptor.h', 'IOLib.h', 'IOLocks.h'):
                (out / 'IOKit' / header).write_text('#include "common.h"\n')
            harness = out / 'test.cpp'
            harness.write_text(HARNESS)
            exe = out / 'test'
            command = [*shlex.split(os.environ.get('CXX', 'g++')), '-std=c++17',
                       '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-pthread',
                       '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                       '-I', str(out), '-I', str(root / 'package/HesWireless'),
                       str(harness), '-o', str(exe)]
            subprocess.run(command, check=True, capture_output=True, text=True)
            for mode in range(22):
                with self.subTest(mode=mode):
                    result = subprocess.run([str(exe), str(mode)], capture_output=True, text=True)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()
