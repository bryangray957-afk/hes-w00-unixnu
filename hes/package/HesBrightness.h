// SPDX-License-Identifier: BSD-2-Clause-Patent
// HES HD224. Keep the validated 17 anchor points and the legacy ABI.
// Control Center and the work loop use the entire interpolated range.
#pragma once
#include <stdint.h>
namespace hes {
constexpr unsigned dbvSteps[]={128,240,400,620,880,1200,1600,2100,2700,3450,
                               4250,5100,6000,7050,8300,9700,11200};
constexpr unsigned lastStep=sizeof(dbvSteps)/sizeof(dbvSteps[0])-1;
constexpr unsigned maxLight=lastStep*256;
// Logical SDR curve for CoreBrightness (16.16 nits). These are control
// points, not a photometer calibration. No HBM or panel-off via slider.
constexpr uint32_t lightCurve[]={2,4,7,13,24,37,54,75,99,130,170,221,285,364,454,478,500};
static_assert(sizeof(lightCurve)==sizeof(dbvSteps),"alignment of UI points");
inline unsigned interpolate(unsigned x,const unsigned *table){
    if(x>=maxLight)return table[lastStep];
    unsigned i=x>>8;
    return table[i]+(((table[i+1]-table[i])*(x&255)+128)>>8);
}
inline unsigned lightNits(unsigned x){
    if(x>=maxLight)return lightCurve[lastStep]<<16;
    unsigned i=x>>8;
    return (lightCurve[i]<<16)+((lightCurve[i+1]-lightCurve[i])*(x&255)<<8);
}
inline unsigned fromNits(unsigned fixed){
    if(fixed<=lightNits(0))return 0;
    if(fixed>=lightNits(maxLight))return maxLight;
    unsigned i=0;
    while(fixed>lightNits((i+1)*256))++i;
    unsigned step=(lightCurve[i+1]-lightCurve[i])<<8;
    return 256*i+(fixed-lightNits(i*256)+step/2)/step;
}
constexpr unsigned fineTag=0x80000000u;
inline unsigned fineCommand(unsigned position,unsigned fadeMs){
    if(position>maxLight)return 0;
    return fineTag|position|((fadeMs>1000?1000:fadeMs)<<16);
}
struct LightRamp {
    unsigned start=0,end=0;
    uint64_t since=0;
    unsigned duration=0;
    bool ambient=false;
    void reset(unsigned actual,unsigned target,uint64_t now,unsigned ms,bool automatic=false){
        start=actual;end=target;since=now;
        ambient=automatic;
        // Blank and recovery from blank are deliberately immediate. Never
        // synthesize a brightness below the known readable minimum.
        duration=(actual==~0u || !actual || !target || target==actual)?0:
                 automatic?(target>actual?540u:840u):ms;
    }
    static unsigned ambientLimit(unsigned applied,bool rising){
        // Cap each successful DCS change, including after a busy period.
        // A large change near black should not be a single bright flash.
        unsigned d=applied/(rising?48:64);
        return d<2?2:d;
    }
    unsigned next(uint64_t now,unsigned applied,unsigned goal) const {
        if(!duration || end!=goal || now<since || !applied || applied==~0u)return goal;
        // Advance one timer tick even if a new drag sample arrived this tick.
        const bool up=end>start;
        const uint64_t elapsed=now-since;
        unsigned value=goal;
        if(elapsed+12<duration){
            uint64_t t=elapsed+12;
            // Smoothstep only for ambient changes. The slider tracks linearly.
            uint64_t span=duration;
            if(ambient){t=t*t*(3*span-2*t);span=span*span*span;}
            unsigned d=unsigned(((up?end-start:start-end)*t+span/2)/span);
            value=up?start+d:start-d;
        }
        if(up?value<=applied:value>=applied)return applied;
        if(!ambient)return value;
        unsigned cap=ambientLimit(applied,up);
        if(up && value-applied>cap)return applied+cap;
        if(!up && applied-value>cap)return applied-cap;
        return value;
    }
};
}
