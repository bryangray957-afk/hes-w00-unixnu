// HES-W00 system transitions, after XNU's final shutdown notifications.
#pragma once
#include <stdint.h>

namespace hes { namespace psci {
constexpr uint32_t versionFn=0x84000000u,offFn=0x84000008u,resetFn=0x84000009u,featuresFn=0x8400000au;
constexpr unsigned off=1,reset=2;
struct Support { int32_t version; unsigned mask; };

// PSCI 0.2 introduced the two system calls. A 1.x conduit can report
// support for the calls independently. Probing must never issue either.
template<class Query> Support probe(Query query){
    Support result={query(versionFn,0),0};
    if(result.version<2)return result;
    if(result.version<0x10000)return {result.version,off|reset};
    if(query(featuresFn,offFn)>=0)result.mask|=off;
    if(query(featuresFn,resetFn)>=0)result.mask|=reset;
    return result;
}

// Values are checked against IOKit in HesSystemPower.inc. Do not redirect
// a failed or unsupported halt to reset, nor consume panic/debug callbacks.
constexpr unsigned halt=0,restart=1,upsHalt=3;
inline uint32_t select(unsigned type,unsigned available){
    if((type==halt || type==upsHalt) && (available&off))return offFn;
    if(type==restart && (available&reset))return resetFn;
    return 0;
}
}}
