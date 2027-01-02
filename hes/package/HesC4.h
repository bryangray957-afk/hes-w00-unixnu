// HES-W00 .117 live DT: cpu-idle-states 3 (E) and 12 (P).
// Same per-CPU retention checks as UniXNU-baldur/BaldurArmCpu R171.
// No cluster, system suspend, reset vector, or cache-off transition.
#pragma once
namespace hesc4 {
constexpr unsigned mask=0xfeu;
constexpr unsigned suspend=0xc4000001u;
constexpr unsigned state=4;
// HES-W00 .117 live DT /cpus/idle-states/{medium,large}-cluster-cl5 (min-residency-us = 9144).
constexpr unsigned cl5State=0x1000054u;
static_assert((state&(1u<<30))==0 && (cl5State&(1u<<30))==0,"retention states only");
constexpr unsigned sgi=1;
constexpr unsigned enables=(1u<<27)|1u|(1u<<sgi);
constexpr uint64_t sgiField=uint64_t(sgi)<<24;
constexpr uint64_t minimum(uint64_t hz,unsigned cpu){
    return (hz*(cpu<6?560ull:686ull)+999999ull)/1000000ull;
}
constexpr uint64_t deepMinimum(uint64_t hz){
    return (hz*9500ull+999999ull)/1000000ull;
}
constexpr unsigned selectState(bool dark,bool deepAllowed,uint64_t remain,
                               uint64_t c4Min,uint64_t deepMin){
    if(dark && deepAllowed && remain>=deepMin)return cl5State;
    if(remain>=c4Min)return state;
    return 0u;
}
constexpr bool routable(unsigned cpu,unsigned online,unsigned delivered){
    return cpu>0 && cpu<8 && online==255u && (delivered&(1u<<cpu));
}
constexpr bool eligible(uint64_t ctl,uint64_t daif,uint64_t group,
                        uint64_t pmr,uint64_t pending,uint64_t at,
                        uint64_t now,uint64_t ticks){
    return (ctl&7)==1 && (daif&0x80) && (group&1) && (pmr&255)>0x80 &&
           (pending&0xffffff)==1023 && at!=~0ull && at>now && at-now>=ticks;
}
}
