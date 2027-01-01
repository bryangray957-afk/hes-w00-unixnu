// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include "QcomSmem.h"
namespace hes { namespace rtc {
// .117 rtc-pm8xxx.ko calls qcom_smem_get(ANY, 135). In the 488-byte
// record the two values loaded at +8/+16 go to .bss+0x68/0x70. Only
// the latter is added in honor_rtc_time_daemon_read_time. No SDAM cell.
constexpr unsigned item=0x87, bytes=0x1e8, field=16;
constexpr uint64_t maximum=0x967a0580u;
enum Reason:unsigned { NotRead, Accepted, Context, SmemMap, Global, Missing,
                       Malformed, Arbiter, Observer, Busy, Counter, Changed, Range };
inline unsigned locate(const QcomSmem &smem,unsigned &out){
    QcomSmemPartition p{};
    if(qcom_smem_partition(&smem,QCOM_SMEM_HOST_GLOBAL,QCOM_SMEM_HOST_GLOBAL,&p))return Global;
    if(p.cacheline<8 || p.cacheline>4096 || (p.size&7u))return Malformed;
    // This runs before the regular SMEM drivers. Walk only aligned,
    // in-partition entries and bound the work even with corrupt metadata.
    const auto rd=[&](unsigned rel){return qcom_smem_read32(&smem,p.offset+rel);};
    const unsigned lower=rd(12),upper=rd(16);
    if(lower<32 || upper<lower || upper>p.size || ((lower|upper)&7))return Malformed;
    const unsigned header=p.cacheline<16?16:p.cacheline;
    unsigned budget=2048;
    for(unsigned cached=0;cached<2;++cached){
        unsigned cursor=cached?p.size:32;
        while(cached?cursor>upper:cursor<lower){
            if(!budget-- || (cached?cursor-upper<header:lower-cursor<16))return Malformed;
            const unsigned entry=cached?cursor-header:cursor;
            const unsigned tag=rd(entry),size=rd(entry+4),pad=rd(entry+8);
            if((tag&65535)!=0xa5a5 || (size&7) || size<=(pad&65535))return Malformed;
            unsigned start;
            if(cached){
                if(size>entry-upper)return Malformed;
                cursor=start=entry-size;
            }else{
                const unsigned skip=pad>>16;
                if((skip&7) || skip>lower-entry-16)return Malformed;
                start=entry+16+skip;
                if(size>lower-start)return Malformed;
                cursor=start+size;
            }
            if((tag>>16)!=item)continue;
            if(size-(pad&65535)!=bytes)return Malformed;
            out=p.offset+start+field;
            return Accepted;
        }
    }
    return Missing;
}
inline uint64_t offset(const QcomSmem &s,unsigned at){
    const unsigned lo=qcom_smem_read32(&s,at),hi=qcom_smem_read32(&s,at+4);
    return lo|(uint64_t(hi)<<32);
}
// D145 on this tablet read PPID 0x061 at APID 78. The command owner
// is EE4. Use only the EE0 read observer. Never pick a different PMIC.
constexpr unsigned apid=78;
inline bool identity(volatile const uint32_t *core,volatile const uint32_t *owner){
    return core && owner && core[0]==0x80000001 && (core[1]&8191)==2048 &&
           (core[0x3000/4+apid]&8191)==0x61 && (owner[apid]&7)==4;
}
template<class Read> bool sample(Read read,uint32_t &seconds){
    unsigned ctrl=0;
    if(!read(0x46,ctrl) || !(ctrl&128))return false;
    for(unsigned k=0;k<2;k++){
        uint32_t value=0;
        for(unsigned i=0;i<4;i++){
            unsigned v=0;
            if(!read(0x48+i,v))return false;
            value|=v<<(8*i);
        }
        unsigned lo=0;
        if(!read(0x48,lo))return false;
        if(lo==(value&255)){
            if(!read(0x46,ctrl) || !(ctrl&128) || value==~0u)return false;
            seconds=value;
            return true;
        }
    }
    return false;
}
inline unsigned combine(uint64_t base,uint64_t again,uint32_t ticks,uint64_t floor,uint64_t &seconds){
    if(base!=again)return Changed;
    // Do not advance the calendar on a missing/stale offset, overflow,
    // clamp to the OEM maximum, or a clock far beyond this daily image.
    if(!base || base>=maximum || ticks>=maximum-base)return Range;
    uint64_t candidate=base+ticks;
    if(candidate<floor || candidate-floor>366ull*86400)return Range;
    seconds=candidate;
    return Accepted;
}
}}
