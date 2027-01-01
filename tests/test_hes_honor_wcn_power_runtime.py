# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Exercise production power state with IOKit/SPMI/RSC substitutes, not hardware."""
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
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>
constexpr unsigned kIOMapAnywhere=1,kIOMapInhibitCache=2,kIOMapReadOnly=4;
inline std::atomic<unsigned> attempts{},locks{},freed{},active{};
inline unsigned mode,arrived,copies,descriptors,maps,mapAttempts;
inline unsigned votes,gpioOps,gpioWrites,failVote,failGpio;
inline uint8_t gpio[256]{};
alignas(16384) inline uint32_t database[0x8000]{};
struct Event { unsigned type,a,b; };
inline std::vector<Event> events;
inline std::mutex gate;
inline std::condition_variable ready;
struct IOLock { std::mutex mutex; };
inline IOLock *IOLockAlloc(){
    ++attempts;if(mode==1)return nullptr;
    auto *p=new IOLock;++locks;
    if(mode==40){
        std::unique_lock<std::mutex> guard(gate);
        ++arrived;ready.notify_all();ready.wait(guard,[]{return arrived==8;});
    }
    return p;
}
inline void IOLockFree(IOLock *p){--locks;++freed;delete p;}
inline void IOLockLock(IOLock *p){p->mutex.lock();assert(++active==1);}
inline void IOLockUnlock(IOLock *p){assert(active.fetch_sub(1)==1);p->mutex.unlock();}
inline void *IOMalloc(size_t n){
    assert(active==1 && n==sizeof(database));if(mode==2)return nullptr;
    auto *p=malloc(n);assert(p);++copies;return p;
}
inline void IOFree(void *p,size_t n){assert(active==1 && copies && n==sizeof(database));--copies;free(p);}
struct IOMemoryMap {
    uintptr_t getVirtualAddress(){return mode==6?0:reinterpret_cast<uintptr_t>(database);}
    size_t getLength(){return mode==5?sizeof(database)-4:sizeof(database);}
    void release(){assert(active==1 && maps);--maps;delete this;}
};
struct IODeviceMemory {
    static IODeviceMemory *withRange(uint64_t base,uint64_t bytes){
        assert(active==1 && base==0x81c60000 && bytes==sizeof(database));
        if(mode==3)return nullptr;
        ++descriptors;return new IODeviceMemory;
    }
    IOMemoryMap *map(unsigned flags){
        assert(active==1 && flags==(kIOMapAnywhere|kIOMapInhibitCache|kIOMapReadOnly));++mapAttempts;
        if(mode==4)return nullptr;
        ++maps;return new IOMemoryMap;
    }
    void release(){assert(active==1 && descriptors);--descriptors;delete this;}
};
inline void IOSleep(unsigned ms){
    assert(active==1 && !copies && !maps && !descriptors);
    assert(ms==2 || ms==5 || ms==20 || ms==100);events.push_back({2,ms,0});std::this_thread::yield();
}
#define OSSafeReleaseNULL(p) do{if(p){(p)->release();(p)=nullptr;}}while(0)
'''

HARNESS = r'''
#include <IOKit/IOLib.h>
#include "HesHonorWcnPower.h"
#include "HesAppsRscProto.h"
#include <cstdio>
static unsigned entries;
#ifdef TEST_WIFI_TRACE
static unsigned traceVotesBefore, traceVotesAfter;
extern "C" void hes_honor_wifi_trace(const char *event, unsigned a, unsigned b){
    assert(active==1);
    if(!strcmp(event,"rsc-vote-before")){
        assert(a<=1 && b<40 && traceVotesBefore==votes && traceVotesAfter==votes);
        ++traceVotesBefore;
    }else if(!strcmp(event,"rsc-vote-after")){
        assert(a<=1 && b<=HES_APPS_RSC_RESPONSE && traceVotesBefore==votes);
        assert(traceVotesAfter+1==votes);++traceVotesAfter;
    }else if(!strcmp(event,"cmd-db-copy-before")){
        assert(a<=1 && b<sizeof(database) && !(b&0x3fff));
    }else if(!strcmp(event,"cmd-db-copy-after")){
        assert(a<=1 && b==sizeof(database));
    }
}
#endif
static void u16(unsigned at,uint16_t v){auto *p=reinterpret_cast<uint8_t *>(database);p[at]=v;p[at+1]=v>>8;}
static void u32(unsigned at,uint32_t v){u16(at,v);u16(at+2,v>>16);}
static void add(const char *name,uint32_t address){
    const unsigned at=144+24*entries++;assert(strlen(name)<=8);
    memcpy(reinterpret_cast<uint8_t *>(database)+at,name,strlen(name));u32(at+16,address);u16(14,entries);
}
static void db(){
    memset(database,0,sizeof(database));entries=0;u32(0,1);u32(4,0x0c0330db);u16(8,4);
    const char *names[]={"L2G_E0","L3G_E0","S1J_E1","S7G_E0","S2J_E1","S7F_E0","S8F_E0"};
    for(unsigned i=0;i<7;++i)add(names[i],0x40000+0x100*i);
    add("QPC0",0x30000);add("vrm.wcal",0x48000);add("C1A_E0",0x50000);
    add("L3I_E0",0x41000);add("L1D_E0",0x41100);
    gpio[4]=0x10;gpio[5]=0x13;
}
extern "C" hes_apps_rsc_result hes_apps_rsc_vote(const uint32_t *address,const uint32_t *value,unsigned count){
    assert(active==1 && !copies && !maps && !descriptors && count==1);
    events.push_back({1,*address,*value});++votes;std::this_thread::yield();
    return votes==failVote?HES_APPS_RSC_IO:HES_APPS_RSC_OK;
}
#ifndef OMIT_SPMI
extern "C" int hes_spmi_channel_info(uint32_t bus,uint32_t ppid,uint32_t *apid,uint32_t *owner){
    assert(active==1 && bus==1 && ppid==0x98c && apid && owner);
    if(++gpioOps==failGpio)return -1;
    *apid=17;*owner=mode==20?1:0;return 0;
}
extern "C" int baldur_spmi_read8(uint32_t bus,uint32_t ppid,uint8_t reg,uint8_t *value){
    assert(active==1 && bus==1 && ppid==0x98c && value);
    if(++gpioOps==failGpio)return -1;
    *value=reg==4 && mode==21?0x11:gpio[reg];return 0;
}
extern "C" int baldur_spmi_write8(uint32_t bus,uint32_t ppid,uint8_t reg,uint8_t value){
    assert(active==1 && bus==1 && ppid==0x98c);
    if(++gpioOps==failGpio)return -1;
    ++gpioWrites;events.push_back({3,reg,value});gpio[reg]=value;return 0;
}
#endif
static void clean(){assert(!active && !copies && !descriptors && !maps);}
static void quarantined(){
    const auto n=events.size();const unsigned v=votes,g=gpioOps,m=mapAttempts;
    assert(hes_honor_wcn_power_get(0) && hes_honor_wcn_power_get(1));
    assert(hes_honor_pcie0_phy_power_get() && hes_honor_wcn_bt_reset(false) && hes_honor_wcn_bt_reset(true));
    assert(events.size()==n && votes==v && gpioOps==g && mapAttempts==m);clean();
}
static void checkShared(){
    assert(events.size()==32);unsigned at=0;
    const unsigned mv[]={1800,1200,1000,960,1012,1352,1960};
    for(unsigned i=0;i<7;++i){
        const unsigned addr[]={0x40008+0x100*i,0x40000+0x100*i,0x40004+0x100*i};
        const unsigned val[]={7,mv[i],1};
        for(unsigned j=0;j<3;++j){const auto e=events[at++];assert(e.type==1 && e.a==addr[j] && e.b==val[j]);}
        const auto e=events[at++];assert(e.type==2 && e.a==5);
    }
    const unsigned addr[]={0x30000,0x48004,0x50004},val[]={0x61000400,1,1};
    for(unsigned j=0;j<3;++j){const auto e=events[at++];assert(e.type==1 && e.a==addr[j] && e.b==val[j]);}
    assert(events[at].type==2 && events[at].a==20);
}
int main(int argc,char **argv){
    assert(argc==2);mode=unsigned(atoi(argv[1]));db();
    assert(hes_honor_wcn_power_get(2)==-1 && !attempts);
    if(mode>=1 && mode<=6){
        assert(hes_honor_wcn_power_get(0));clean();assert(!votes && !gpioOps);mode=0;
    }else if(mode==10 || mode==11){
        reinterpret_cast<uint8_t *>(database)[144+24*(mode==10?9:11)]='!';
        const int rc=mode==10?hes_honor_wcn_power_get(0):hes_honor_pcie0_phy_power_get();
        assert(rc==-13 && !votes && !gpioOps);clean();db();mode=0;
    }else if(mode>=100 && mode<124){
        failVote=mode-99;assert(hes_honor_wcn_power_get(1));
        assert(votes==failVote && !gpioOps);quarantined();return 0;
    }else if(mode>=200 && mode<206){
        failVote=mode-199;assert(hes_honor_pcie0_phy_power_get());
        assert(votes==failVote && !gpioOps);quarantined();return 0;
    }else if(mode>=300 && mode<330){
        failGpio=mode-299;assert(hes_honor_wcn_power_get(1));
        assert(votes==24 && gpioOps==failGpio);quarantined();return 0;
    }else if(mode==20 || mode==21){
        assert(hes_honor_wcn_power_get(1) && votes==24 && !gpioWrites);quarantined();return 0;
    }else if(mode==30){
        assert(hes_honor_wcn_power_get(1) && votes==24 && !gpioOps);quarantined();return 0;
    }else if(mode==40){
        std::vector<std::thread> workers;
        for(unsigned i=0;i<8;++i)workers.emplace_back([i]{
            for(unsigned n=0;n<500;++n){assert(!hes_honor_wcn_power_get(i%2));assert(!hes_honor_pcie0_phy_power_get());}
        });
        for(auto &w:workers)w.join();
        assert(votes==30 && gpioOps==30 && gpioWrites==12 && mapAttempts==2);
        assert(attempts==8 && locks==1 && freed==7);clean();return 0;
    }
    assert(hes_honor_wcn_bt_reset(true) && !votes && !gpioOps);
    assert(!hes_honor_wcn_power_get(0) && votes==24 && !gpioOps);checkShared();
    assert(!hes_honor_wcn_power_get(0) && votes==24);
    assert(!hes_honor_pcie0_phy_power_get() && votes==30);
    assert(!hes_honor_pcie0_phy_power_get() && votes==30);
    assert(!hes_honor_wcn_power_get(1) && gpioOps==30 && gpioWrites==12 && gpio[0x44]==0x80);
    const auto n=events.size();
    assert(!hes_honor_wcn_power_get(1) && events.size()==n);
    assert(!hes_honor_wcn_bt_reset(false) && gpio[0x44]==0);
    assert(!hes_honor_wcn_power_get(1) && gpioOps==75 && gpio[0x44]==0x80);
    assert(!hes_honor_wcn_bt_reset(true) && gpioOps==90);
    clean();assert(locks==1);
    puts("Honor WCN runtime: complete plans before writes, ordered acknowledgements, cleanup, state and quarantine passed.");
}
'''


@unittest.skipUnless(os.name == 'posix', 'requires POSIX compiler and sanitizers')
class HonorWcnPowerRuntimeTests(unittest.TestCase):
    def test_runtime(self):
        root = Path(__file__).resolve().parents[1]
        wireless = root / 'package/HesWireless'
        touch = root / 'package/HesTouch'
        with tempfile.TemporaryDirectory(prefix='hes-wcn-power-') as temp:
            out = Path(temp)
            (out / 'IOKit').mkdir()
            (out / 'common.h').write_text(STUB)
            for header in ('IODeviceMemory.h', 'IOLib.h', 'IOLocks.h'):
                (out / 'IOKit' / header).write_text('#include "common.h"\n')
            (out / 'test.cpp').write_text(HARNESS)
            flags = ['-O1', '-g', '-Wall', '-Wextra', '-Werror',
                     '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                     '-I', str(out), '-I', str(wireless), '-I', str(touch)]
            objects = []
            for source in (wireless / 'HesHonorWcnPowerProto.c', touch / 'HesQcomRpmh.c'):
                obj = out / (source.stem + '.o')
                self.run_command([*shlex.split(os.environ.get('CC', 'gcc')),
                                  '-std=c11', *flags, '-c', str(source), '-o', str(obj)])
                objects.append(str(obj))
            for absent, traced in ((False, False), (True, False), (False, True)):
                exe = out / ('test-absent' if absent else 'test-traced' if traced else 'test')
                self.run_command([*shlex.split(os.environ.get('CXX', 'g++')),
                                  '-std=c++17', *flags, '-pthread', '-Dweak_import=weak',
                                  *(['-DOMIT_SPMI'] if absent else []),
                                  *(['-DTEST_WIFI_TRACE'] if traced else []),
                                  str(out / 'test.cpp'), str(wireless / 'HesHonorWcnPower.cpp'),
                                  *objects, '-o', str(exe)])
                modes = [30] if absent else [0, *range(1, 7), 10, 11, 20, 21, 40,
                                             *range(100, 124), *range(200, 206), *range(300, 330)]
                for mode in modes:
                    with self.subTest(absent_spmi=absent, traced=traced, mode=mode):
                        self.run_command([str(exe), str(mode)])

    def run_command(self, command):
        result = subprocess.run(command, capture_output=True, text=True, timeout=45)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()
