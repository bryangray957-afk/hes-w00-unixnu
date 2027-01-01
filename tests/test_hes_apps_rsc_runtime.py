# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Test production RSC mapping, bounds, lifetime and serialization with substitutes."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

STUB = r'''
#pragma once
#include <atomic>
#include <cassert>
#include <condition_variable>
#include <cstdint>
#include <mutex>
using IOOptionBits=unsigned;
constexpr unsigned kIOMapAnywhere=1,kIOMapInhibitCache=2;
inline std::atomic<unsigned> attempts{}, locks{}, freed{}, active{}, descriptors{}, maps{}, mapAttempts{};
inline unsigned mode, arrived;
inline std::mutex gate;
inline std::condition_variable ready;
alignas(16384) inline uint32_t registers[0x4000]{};
struct IOLock { std::mutex mutex; };
inline IOLock *IOLockAlloc() {
    ++attempts; if(mode==1)return nullptr;
    auto *p=new IOLock; ++locks;
    if(mode==6){
        std::unique_lock<std::mutex> guard(gate);
        ++arrived; ready.notify_all(); ready.wait(guard,[]{return arrived==8;});
    }
    return p;
}
inline void IOLockFree(IOLock *p){--locks;++freed;delete p;}
inline void IOLockLock(IOLock *p){p->mutex.lock();assert(++active==1);}
inline void IOLockUnlock(IOLock *p){assert(active.fetch_sub(1)==1);p->mutex.unlock();}
struct IOMemoryMap {
    uintptr_t getVirtualAddress(){return mode==5?0:reinterpret_cast<uintptr_t>(registers);}
    size_t getLength(){return mode==4?0xffff:0x10000;}
    void release(){assert(maps);--maps;delete this;}
};
struct IODeviceMemory {
    static IODeviceMemory *withRange(uint64_t base,uint64_t bytes){
        assert(active==1 && base==0x18920000 && bytes==0x10000);
        if(mode==2)return nullptr;
        ++descriptors;return new IODeviceMemory;
    }
    IOMemoryMap *map(unsigned flags){
        assert(active==1 && flags==(kIOMapAnywhere|kIOMapInhibitCache));++mapAttempts;
        if(mode==3)return nullptr;
        ++maps;return new IOMemoryMap;
    }
    void release(){assert(descriptors);--descriptors;delete this;}
};
inline void IODelay(unsigned us){assert(us==10 && active==1);}
#define OSSafeReleaseNULL(p) do{if(p){(p)->release();(p)=nullptr;}}while(0)
'''

HARNESS = r'''
#include <IOKit/IOLib.h>
#include "HesAppsRscProto.h"
#include <cstdlib>
#include <thread>
#include <vector>
#include <cstdio>
unsigned transactions;
hes_apps_rsc_owner *identity;
extern "C" hes_apps_rsc_result hes_apps_rsc_transaction(hes_apps_rsc_owner *owner,
    const hes_apps_rsc_io *io,const uint32_t *addresses,const uint32_t *values,unsigned count){
    assert(active==1 && maps==1 && !descriptors && count==1 && *addresses==0x40000 && *values==1800);
    if(identity)assert(identity==owner);else identity=owner;
    uint32_t readback=0;
    assert(!io->read(io->ctx,1,&readback) && !io->read(io->ctx,0x10000,&readback));
    assert(!io->read(io->ctx,0,nullptr));
    assert(!io->write(io->ctx,3,0) && !io->write(io->ctx,0x10000,0));
    const unsigned before=transactions;
    assert(io->write(io->ctx,0xfffc,before));
    std::this_thread::yield();
    assert(io->read(io->ctx,0xfffc,&readback) && readback==before);
    assert(before==transactions); ++transactions; io->delay(io->ctx);
    return HES_APPS_RSC_OK;
}
hes_apps_rsc_result vote(){const uint32_t address=0x40000,value=1800;return hes_apps_rsc_vote(&address,&value,1);}
int main(int argc,char **argv){
    assert(argc==2);mode=unsigned(atoi(argv[1]));
    if(mode && mode<6){
        assert(vote()==HES_APPS_RSC_IO);
        assert(!transactions && !maps && !descriptors && !active);
        mode=0;
    }
    std::vector<std::thread> workers;
    for(unsigned i=0;i<8;++i)workers.emplace_back([]{for(unsigned n=0;n<1000;++n)assert(vote()==HES_APPS_RSC_OK);});
    for(auto &worker:workers)worker.join();
    assert(transactions==8000 && maps==1 && locks==1 && !active && !descriptors);
    if(mode==6)assert(attempts==8 && freed==7 && mapAttempts==1);
    assert(vote()==HES_APPS_RSC_OK && transactions==8001 && maps==1);
    puts("Apps RSC runtime: mapping failure/retry, retained owner, MMIO bounds and serialized clients passed.");
}
'''


@unittest.skipUnless(os.name == 'posix', 'requires POSIX compiler and sanitizers')
class AppsRscRuntimeTests(unittest.TestCase):
    def test_runtime(self):
        root = Path(__file__).resolve().parents[1]
        source = root / 'package/HesTouch'
        with tempfile.TemporaryDirectory(prefix='hes-apps-rsc-') as temp:
            out = Path(temp)
            (out / 'IOKit').mkdir()
            (out / 'common.h').write_text(STUB)
            for header in ('IODeviceMemory.h', 'IOLib.h', 'IOLocks.h'):
                (out / 'IOKit' / header).write_text('#include "common.h"\n')
            (out / 'test.cpp').write_text(HARNESS)
            exe = out / 'test'
            command = [*shlex.split(os.environ.get('CXX', 'g++')), '-std=c++17',
                       '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-pthread',
                       '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                       '-I', str(out), '-I', str(source), str(out / 'test.cpp'),
                       str(source / 'HesAppsRsc.cpp'), '-o', str(exe)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            for mode in range(7):
                with self.subTest(mode=mode):
                    result = subprocess.run([str(exe), str(mode)], capture_output=True,
                                            text=True, timeout=30)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()
