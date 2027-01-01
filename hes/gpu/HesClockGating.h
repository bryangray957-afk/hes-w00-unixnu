// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// A840, HES-W00 .117. Match the KGSL gen8_2_0_ao_hwcg_regs selected by
// this device, and the post-boot handoff in Baldur gpu_enable_hwcg().
// This never drops GPU_SET, enables IFPC or changes an OPP.
extern "C++" {
namespace HesClockGating {
struct Register {uint32_t word,value;};
constexpr Register ao[]={
    {0x23b09,0x02220000},
    {0x23b0a,0x00110111},
    {0x23b0b,0x00055555},
};
constexpr uint32_t global=0x9a,load=0x9b,trigger=0x9c,status=0x9f;
enum Result : unsigned {Skipped,Enabled,Unknown,IoError,Timeout,Unconfirmed};

template<class Port> Result enable(Port &p){
    if(!p.ready())return Skipped;
    uint32_t original=0;
    if(!p.read(global,original) || original>1)return Unknown;
    // Validate all mapped words before the first write. No initial values
    // are used as proof that the load completed.
    for(auto reg:ao){
        uint32_t value=0;
        if(!p.readAo(reg.word,value) || value==UINT32_MAX)return Unknown;
    }
    for(auto reg:ao)if(!p.writeAo(reg.word,reg.value))return IoError;
    if(!p.write(global,1) || !p.write(load,1) || !p.write(trigger,1))return IoError;
    // As in the .117 driver, keep clocks forced on if the handoff times out.
    for(unsigned i=0;i<3;++i){
        p.delayUs();
        uint32_t done=0;
        if(!p.read(status,done) || done==UINT32_MAX)return IoError;
        if(!(done&1u))continue;
        if(!p.ready())return Unconfirmed;
        if(!p.write(global,0))return IoError;
        uint32_t final=1;
        if(!p.read(global,final) || final!=0)return Unconfirmed;
        return Enabled;
    }
    return Timeout;
}
}
}
