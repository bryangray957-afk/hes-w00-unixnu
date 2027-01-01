// SPDX-License-Identifier: BSD-2-Clause-Patent
// One read during IOKitInitializeTime. No allocation in SMEM and no PMIC
// writes. Only issue EXT_READL on the same EE0 observer used by D145.
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <machine/machine_routines.h>
#include "HesRtc.h"
extern "C" int hes_try_spmi();
extern "C" void hes_leave_spmi();
namespace {
struct Mapping {
    IOMemoryMap *map=nullptr;
    volatile uint32_t *v=nullptr;
    ~Mapping(){if(map)map->release();}
    bool open(uint64_t address,uint64_t bytes){
        if(!address || !bytes || ((address|bytes)&16383))return false;
        auto *d=IODeviceMemory::withRange(address,bytes);
        if(!d)return false;
        map=d->map(kIOMapAnywhere|kIOMapInhibitCache);
        d->release();
        if(!map || map->getLength()<bytes)return false;
        v=reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress());
        return v!=nullptr;
    }
};
inline void barrier(){__asm__ volatile("dsb sy":::"memory");}
}
extern "C" unsigned hes_board_rtc(uint64_t floor,uint64_t *utc){
    using namespace hes::rtc;
    if(!utc || !ml_get_interrupts_enabled() || ml_at_interrupt_context())return Context;
    Mapping ram,core,owners,obs;
    if(!ram.open(0x81d00000,0x200000))return SmemMap;
    const QcomSmem s={reinterpret_cast<volatile uint8_t *>(ram.v),0x200000};
    unsigned pos=0,why=locate(s,pos);
    if(why!=Accepted)return why;
    const uint64_t adjust=offset(s,pos);
    if(!adjust || adjust>=maximum)return Range;
    // The 16 KiB maps cover the two D145 tables without unaligned ranges.
    if(!core.open(0xc400000,0x8000) || !owners.open(0xc428000,0x4000))return Arbiter;
    const auto own=owners.v+0x2000/4;
    if(!identity(core.v,own) || !obs.open(0xc4c0000,0x4000))return Observer;
    auto *ch=obs.v+apid*32/4;
    auto get=[&](unsigned off,unsigned &v){
        if(off!=0x46 && (off<0x48 || off>0x4b))return false;
        barrier();
        if(!identity(core.v,own))return false;
        ch[0]=(1u<<27)|(off<<4);
        barrier();
        for(unsigned i=0;i<100;i++){
            const unsigned state=ch[2];
            if(state&1){
                barrier();
                if(state!=1)return false;
                v=ch[6]&255;
                return true;
            }
            IODelay(1);
        }
        return false;
    };
    uint32_t count=0;
    if(!hes_try_spmi())return Busy;
    const bool ok=sample(get,count);
    hes_leave_spmi();
    if(!ok)return Counter;
    barrier();
    unsigned check=0;
    if(locate(s,check)!=Accepted || check!=pos)return Changed;
    return combine(adjust,offset(s,pos),count,floor,*utc);
}
