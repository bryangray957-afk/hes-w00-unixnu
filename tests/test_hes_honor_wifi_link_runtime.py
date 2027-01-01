# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Actual C++ startup/mapping owner; sequencer and kernel services substituted."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

STUB = r'''
#pragma once
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <vector>
using thread_t=void *; using wait_result_t=int;
constexpr thread_t THREAD_NULL=nullptr; constexpr int KERN_SUCCESS=0;
constexpr unsigned kIOMapAnywhere=1,kIOMapInhibitCache=2;
inline unsigned mode,attempts,maps,descriptors,threads,terminated,sleeps,runs,pairCalls,powerCalls;
inline unsigned failMap;
inline std::vector<unsigned> sleepDurations;
struct IOMemoryMap;
inline std::vector<IOMemoryMap *> retained;
struct IOMemoryMap {
    uint64_t physical;size_t bytes;uint8_t *data;
    IOMemoryMap(uint64_t p,size_t n):physical(p),bytes(n),data(static_cast<uint8_t *>(calloc(1,n))){assert(data);}
    uintptr_t getVirtualAddress(){return mode==8?0:reinterpret_cast<uintptr_t>(data);}
    size_t getLength(){return mode==7?bytes-4:bytes;}
    void release(){--maps;free(data);data=nullptr;}
};
struct IODeviceMemory {
    uint64_t physical;size_t bytes;
    static IODeviceMemory *withRange(uint64_t p,size_t n){
        assert(!(p&0x3fff) && !(n&0x3fff));
        assert(p!=0x0f000000 && p!=0x15000000 && p!=0xb0000000);
        ++descriptors;return new IODeviceMemory{p,n};
    }
    IOMemoryMap *map(unsigned flags){
        assert(flags==(kIOMapAnywhere|kIOMapInhibitCache));
        if(++attempts==failMap)return nullptr;
        auto *p=new IOMemoryMap(physical,bytes);retained.push_back(p);++maps;return p;
    }
    void release(){--descriptors;delete this;}
};
#define OSSafeReleaseNULL(x) do{if(x){(x)->release();(x)=nullptr;}}while(0)
inline void IOSleep(unsigned ms){assert(ms==1 || ms==10 || ms==50 || ms==100);++sleeps;sleepDurations.push_back(ms);}
inline void IODelay(unsigned){assert(false);}
inline bool PE_parse_boot_argn(const char *key,void *out,unsigned n){
    assert(n==4);auto *p=static_cast<unsigned *>(out);
    if(!strcmp(key,"honorwifi")){if(mode==1)return false;*p=mode==2?0:mode==3?6:mode>=18?5:mode>=16?4:mode>=14?3:mode==13?2:1;return true;}
    assert(!strcmp(key,"hes-wifi"));*p=mode==4?3:0;return mode==4;
}
inline int kernel_thread_start(void (*fn)(void *,int),void *arg,thread_t *out){
    ++threads;if(mode==5)return -1;*out=reinterpret_cast<void *>(1);fn(arg,0);return 0;
}
inline void thread_deallocate(thread_t){}
inline thread_t current_thread(){return nullptr;}
inline void thread_terminate(thread_t){++terminated;}
'''
HARNESS = r'''
#include "kernel_stub.h"
#include "HesHonorWifiLink.h"
#include "HesHonorWifiFirmware.h"
#include "HesWcn7850Hw.h"
static const uint8_t qmp[]={0x40,0x14,3,0};
extern "C" bool hes_display_first_flip_seen(){return mode!=6;}
extern "C" int baldur_addon_fw_get_cached(const char *name,const uint8_t **data,uint32_t *bytes){
    assert(!strcmp(name,"wifi-qmp.bin"));if(mode==9)return -1;
    *data=qmp;*bytes=sizeof(qmp);return 0;
}
extern "C" bool hes_honor_wifi_qmp_valid(const uint8_t *p,size_t n){assert(p==qmp && n==4);return mode!=10;}
extern "C" int hes_honor_wcn_power_get(unsigned radio){assert(!radio);++powerCalls;return 0;}
extern "C" int hes_honor_pcie0_phy_power_get(){++powerCalls;return 0;}
extern "C" bool hes_apps_gcc_vote_or(uint32_t off,uint32_t bits){assert(off>=0x52000 && off<=0x52018 && bits);return true;}
extern "C" bool hes_honor_wifi_firmware_load(uint32_t sel,bool seen,hes_honor_wifi_cache_get,hes_honor_wifi_firmware *){
    assert(seen && sel==2);++pairCalls;return mode!=12;
}
extern "C" bool hes_honor_wifi_link_run(const hes_honor_wifi_link_io *io,const uint8_t *p,size_t n,hes_honor_wifi_link_result *out){
    ++runs;assert(p==qmp && n==4 && maps==15 && !descriptors);
    uint32_t value=0;
    for(uint64_t pa:{0x0f000000ull,0x15000618ull,0x0f1ad000ull,0xb0000000ull,0x400000003ull,0x01c08000ull}){
        assert(!io->read(io->ctx,pa,&value));assert(!io->write(io->ctx,pa,1));
    }
    for(uint64_t pa:{0x40400224ull,0x400100000ull,0x400100008ull,0x40010000cull})assert(!io->write(io->ctx,pa,1));
    for(uint64_t pa:{0x0f110004ull,0x0f166004ull}){
        assert(io->write(io->ctx,pa,2));assert(io->read(io->ctx,pa,&value) && value==2);
    }
    assert(!io->supplies(io->ctx,0) && !io->supplies(io->ctx,1));
    out->phase=mode==11?HES_WIFI_LINK_BAR:HES_WIFI_LINK_READY;out->selector=2;out->wrote=true;
    io->delay_us(io->ctx,50000);io->delay_us(io->ctx,100000);
    return mode!=11;
}
extern "C" bool hes_honor_wifi_hold_reset_low(const hes_honor_wifi_link_io *io,const uint8_t *p,size_t n,hes_honor_wifi_link_result *out){
    assert(mode==14 || mode==15);++runs;assert(p==qmp && n==4 && maps==15 && !descriptors);
    assert(!io->supplies(io->ctx,0) && !io->supplies(io->ctx,1));
    assert(io->write(io->ctx,0x0f110004,0) && io->write(io->ctx,0x0f166004,0));
    out->phase=HES_WIFI_LINK_RESET;out->wrote=true;
    io->delay_us(io->ctx,10000);
    return mode!=15;
}
extern "C" bool hes_honor_wifi_hold_wlan_released(const hes_honor_wifi_link_io *io,const uint8_t *p,size_t n,hes_honor_wifi_link_result *out){
    assert(mode==16 || mode==17);++runs;assert(p==qmp && n==4 && maps==15 && !descriptors);
    assert(!io->supplies(io->ctx,0) && !io->supplies(io->ctx,1));
    assert(io->write(io->ctx,0x0f110004,0) && io->write(io->ctx,0x0f166004,0));
    out->phase=HES_WIFI_LINK_RESET;out->wrote=true;
    io->delay_us(io->ctx,10000);
    assert(io->write(io->ctx,0x0f110004,2));
    io->delay_us(io->ctx,50000);
    return mode!=17;
}
extern "C" bool hes_honor_wifi_hold_clocks_ready(const hes_honor_wifi_link_io *io,const uint8_t *p,size_t n,hes_honor_wifi_link_result *out){
    assert(mode==18 || mode==19);++runs;assert(p==qmp && n==4 && maps==15 && !descriptors);
    assert(!io->supplies(io->ctx,0) && !io->supplies(io->ctx,1));
    assert(io->write(io->ctx,0x0f110004,0) && io->write(io->ctx,0x0f166004,0));
    out->phase=HES_WIFI_LINK_RESET;out->wrote=true;
    io->delay_us(io->ctx,10000);
    assert(io->write(io->ctx,0x0f110004,2));
    io->delay_us(io->ctx,50000);
    out->phase=HES_WIFI_LINK_CLOCKS;
    assert(io->write(io->ctx,HES_WCN_GCC_BASE+0x52008,0x6f));
    io->delay_us(io->ctx,1000);
    return mode!=19;
}
static unsigned latch(uint64_t pa){
    unsigned n=0;for(auto *p:retained)if(p->data && pa>=p->physical && pa-p->physical<p->bytes){
        n=*reinterpret_cast<uint32_t *>(p->data+pa-p->physical);if(n)return n;
    }return 0;
}
int main(int argc,char **argv){
    assert(argc==3);mode=unsigned(atoi(argv[1]));failMap=unsigned(atoi(argv[2]));
    assert(hes_honor_wifi_link_start()==(mode!=1));
    assert(hes_honor_wifi_link_start()==(mode!=1));
    const bool started=mode==0 || mode>=6;
    assert(threads==unsigned(started || mode==5));
    const bool sequenced=started && mode!=6 && mode!=7 && mode!=8 && mode!=9 && mode!=10 && !failMap;
    assert(runs==unsigned(sequenced));assert(!descriptors);
    if(sequenced){
        assert(maps==15 && powerCalls==2 && pairCalls==unsigned(mode!=11 && mode<14));
        const unsigned want=(mode==11 || mode==12 || mode>=14)?0:2;
        assert(latch(0x0f110004)==(mode>=16?2:want) && latch(0x0f166004)==want);
        if(mode>=18)assert(sleepDurations==std::vector<unsigned>({10,50,1}));
        else if(mode>=16)assert(sleepDurations==std::vector<unsigned>({10,50}));
        else if(mode>=14)assert(sleepDurations==std::vector<unsigned>({10}));
    }else assert(!maps && !powerCalls && !pairCalls);
    if(mode==6)assert(sleeps==200);
    for(auto *p:retained){if(p->data)p->release();delete p;}
    std::puts("Honor Wi-Fi link runtime: one-shot owner, bounds, cleanup/quarantine OK");
}
'''

@unittest.skipUnless(os.name == 'posix', 'requires POSIX compiler and sanitizers')
class HonorWifiLinkRuntimeTests(unittest.TestCase):
    def test_runtime(self):
        root=Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as directory:
            tmp=Path(directory)
            (tmp/'kernel_stub.h').write_text(STUB)
            for name in ('IOKit/IODeviceMemory.h','IOKit/IOLib.h','kern/thread.h','kern/sched_prim.h','pexpert/pexpert.h'):
                path=tmp/name;path.parent.mkdir(parents=True,exist_ok=True);path.write_text('#include "kernel_stub.h"'+chr(10))
            (tmp/'harness.cpp').write_text(HARNESS)
            binary=tmp/'runtime'
            command=[*shlex.split(os.environ.get('CXX','g++')),'-std=c++17','-O1','-g','-Wall','-Wextra','-Werror',
                     '-fsanitize=address,undefined','-fno-omit-frame-pointer','-fno-pie','-no-pie',
                     '-I'+str(tmp),'-I'+str(root/'package/HesWireless'),
                     str(root/'package/HesWireless/HesHonorWifiLink.cpp'),str(tmp/'harness.cpp'),'-o',str(binary)]
            compiled=subprocess.run(command,capture_output=True,text=True)
            self.assertEqual(compiled.returncode,0,compiled.stdout+compiled.stderr)
            for mode,fail in ([(n,0) for n in range(20)]+
                              [(mode,n) for mode in (0,14,16,18) for n in range(1,16)]):
                with self.subTest(mode=mode,fail_map=fail):
                    ran=subprocess.run([str(binary),str(mode),str(fail)],capture_output=True,text=True)
                    self.assertEqual(ran.returncode,0,ran.stdout+ran.stderr)
                    if mode >= 18 and not fail:
                        self.assertIn('HES WIFI TRACE: clocks-prefix-before', ran.stdout)
                        self.assertIn('HES WIFI TRACE: clocks-prefix-after', ran.stdout)
                        self.assertIn('HES WIFI CLOCK: reached='+str(int(mode==18))+' phase=3', ran.stdout)
                        for forbidden in ('HES WIFI WLAN:', 'HES WIFI HOLD:',
                                          'HES WIFI LINK: linked=', 'HES WIFI TRACE: sequence-before'):
                            self.assertNotIn(forbidden, ran.stdout)
                        for us in (10000,50000):
                            self.assertIn('delay-before a='+str(us)+' b=2', ran.stdout)
                            self.assertIn('delay-after a='+str(us)+' b=2', ran.stdout)
                    elif mode >= 16 and not fail:
                        self.assertIn('HES WIFI TRACE: wlan-release-prefix-before', ran.stdout)
                        self.assertIn('HES WIFI TRACE: wlan-release-prefix-after', ran.stdout)
                        self.assertIn('HES WIFI WLAN: reached='+str(int(mode==16)), ran.stdout)
                        self.assertNotIn('HES WIFI HOLD:', ran.stdout)
                        self.assertNotIn('HES WIFI LINK: linked=', ran.stdout)
                        self.assertNotIn('HES WIFI TRACE: sequence-before', ran.stdout)
                        for us in (10000,50000):
                            self.assertIn('delay-before a='+str(us)+' b=2', ran.stdout)
                            self.assertIn('delay-after a='+str(us)+' b=2', ran.stdout)
                    elif mode >= 14 and not fail:
                        self.assertIn('HES WIFI TRACE: reset-low-prefix-before', ran.stdout)
                        self.assertIn('HES WIFI HOLD: reached='+str(int(mode==14)), ran.stdout)
                        self.assertNotIn('HES WIFI LINK: linked=', ran.stdout)
                        self.assertNotIn('HES WIFI TRACE: sequence-before', ran.stdout)
                        self.assertIn('delay-before a=10000 b=2', ran.stdout)
                        self.assertIn('delay-after a=10000 b=2', ran.stdout)
                    elif mode >= 14:
                        self.assertNotIn('HES WIFI HOLD:', ran.stdout)
                        self.assertNotIn('HES WIFI WLAN:', ran.stdout)
                        self.assertNotIn('HES WIFI CLOCK:', ran.stdout)
                        self.assertNotIn('reset-low-prefix-before', ran.stdout)
                        self.assertNotIn('wlan-release-prefix-before', ran.stdout)
                        self.assertNotIn('clocks-prefix-before', ran.stdout)
                    elif mode == 13:
                        self.assertIn('HES WIFI TRACE: startup-accepted', ran.stdout)
                        self.assertIn('HES WIFI TRACE: sequence-after', ran.stdout)
                        self.assertIn('op=read edge=before', ran.stdout)
                        self.assertIn('op=read edge=after', ran.stdout)
                        self.assertIn('op=write edge=after-ok', ran.stdout)
                        self.assertIn('delay-before a=50000', ran.stdout)
                        self.assertIn('delay-after a=100000', ran.stdout)
                    else:
                        self.assertNotIn('HES WIFI TRACE:', ran.stdout)

if __name__=='__main__':unittest.main()
