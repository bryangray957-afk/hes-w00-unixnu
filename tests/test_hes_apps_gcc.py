# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Actual retained clock owner under competing GPU/touch/WLAN writers."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

STUB=r'''
#pragma once
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>
constexpr unsigned kIOMapAnywhere=1,kIOMapInhibitCache=2;
inline unsigned mode,descriptors,maps,mapAttempts;
inline std::atomic<unsigned> allocations{},freed{},active{};
alignas(16384) inline uint32_t registers[4096]{};
struct IOLock{std::mutex mutex;};
inline IOLock *IOLockAlloc(){if(mode==1)return nullptr;++allocations;return new IOLock;}
inline void IOLockFree(IOLock *p){++freed;delete p;}
inline void IOLockLock(IOLock *p){p->mutex.lock();assert(active.fetch_add(1)==0);}
inline void IOLockUnlock(IOLock *p){assert(active.fetch_sub(1)==1);p->mutex.unlock();}
struct IOMemoryMap{
    uintptr_t getVirtualAddress(){return mode==5?0:reinterpret_cast<uintptr_t>(registers);}
    size_t getLength(){return mode==4?0x3ffc:0x4000;}
    void release(){assert(active==1 && maps);--maps;delete this;}
};
struct IODeviceMemory{
    static IODeviceMemory *withRange(uint64_t p,size_t n){
        assert(active==1 && p==0x150000 && n==0x4000);
        if(mode==2)return nullptr;
        ++descriptors;return new IODeviceMemory;
    }
    IOMemoryMap *map(unsigned flags){
        assert(active==1 && flags==(kIOMapAnywhere|kIOMapInhibitCache));++mapAttempts;
        if(mode==3)return nullptr;
        ++maps;return new IOMemoryMap;
    }
    void release(){assert(active==1 && descriptors);--descriptors;delete this;}
};
#define OSSafeReleaseNULL(x) do{if(x){(x)->release();(x)=nullptr;}}while(0)
'''
HARNESS=r'''
#include "kernel_stub.h"
#include "HesAppsGcc.h"
int main(int argc,char **argv){
    assert(argc==2);mode=unsigned(atoi(argv[1]));
    assert(!hes_apps_gcc_vote_or(0x52004,1));
    assert(!hes_apps_gcc_vote_or(0x52008,1u<<17));
    assert(!hes_apps_gcc_vote_or(0x52000,0));assert(!allocations && !maps);
    if(mode>=1 && mode<=5){
        assert(!hes_apps_gcc_vote_or(0x52000,1u<<15));assert(!maps && !descriptors);
        mode=0;assert(hes_apps_gcc_vote_or(0x52000,1u<<15));
    }
    if(mode==6){
        registers[0x2000/4]=UINT32_MAX;
        assert(!hes_apps_gcc_vote_or(0x52000,1u<<15));
        assert(registers[0x2000/4]==UINT32_MAX);
        registers[0x2000/4]=0;assert(hes_apps_gcc_vote_or(0x52000,1u<<15));
    }
    // Unowned/reserved bits already set by firmware must remain set.
    registers[0x2000/4]|=1u<<2;registers[0x2008/4]=1u<<29;
    constexpr uint32_t gpu=(1u<<15)|(1u<<16), wlan0=(1u<<12)|(1u<<19)|(1u<<22);
    constexpr uint32_t touch=(15u<<18)|(1u<<24);
    const uint32_t offsets[]={0x52000,0x52000,0x52008,0x52008,0x52018};
    const uint32_t votes[]={gpu,wlan0,touch,0x7f,1u<<31};
    std::vector<std::thread> threads;
    for(unsigned i=0;i<10;++i)threads.emplace_back([&,i]{
        for(unsigned n=0;n<1000;++n)assert(hes_apps_gcc_vote_or(offsets[i%5],votes[i%5]));
    });
    for(auto &t:threads)t.join();
    assert(registers[0x2000/4]==(gpu|wlan0|(1u<<2)));
    assert(registers[0x2008/4]==(touch|0x7f|(1u<<29)));
    assert(registers[0x2018/4]==(1u<<31));
    assert(maps==1 && !descriptors && !active && allocations-freed==1);
}
'''

@unittest.skipUnless(os.name=='posix','requires POSIX compiler and sanitizers')
class AppsGccTests(unittest.TestCase):
    def test_runtime(self):
        root=Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as directory:
            tmp=Path(directory);(tmp/'kernel_stub.h').write_text(STUB)
            for name in ('IOKit/IODeviceMemory.h','IOKit/IOLib.h','IOKit/IOLocks.h'):
                p=tmp/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_text('#include "kernel_stub.h"'+chr(10))
            (tmp/'test.cpp').write_text(HARNESS)
            binary=tmp/'test'
            cmd=[*shlex.split(os.getenv('CXX','g++')),'-std=c++17','-O1','-g','-Wall','-Wextra','-Werror',
                 '-pthread','-fsanitize=address,undefined','-fno-omit-frame-pointer','-fno-pie','-no-pie',
                 '-I'+str(tmp),'-I'+str(root/'package/HesTouch'),str(root/'package/HesTouch/HesAppsGcc.cpp'),
                 str(tmp/'test.cpp'),'-o',str(binary)]
            compiled=subprocess.run(cmd,capture_output=True,text=True)
            self.assertEqual(compiled.returncode,0,compiled.stdout+compiled.stderr)
            for mode in range(7):
                with self.subTest(mode=mode):
                    p=subprocess.run([str(binary),str(mode)],capture_output=True,text=True)
                    self.assertEqual(p.returncode,0,p.stdout+p.stderr)

if __name__=='__main__':unittest.main()
