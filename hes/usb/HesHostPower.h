// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
namespace hesusb {
// Like Baldur and Sheng, keep attached root ports out of premature U3 on
// this platform. Only suppress the link write strobe, never acknowledge
// PORTSC changes or request power, enable or resume on behalf of xHCI.
struct RootPower {
    static constexpr uint32_t pls=15u<<5, power=1u<<9, strobe=1u<<16;
    static constexpr uint32_t disable=1u<<1, reset=(1u<<4)|(1u<<31);
    static constexpr uint32_t u3=3u<<5;
    static constexpr bool suspend(uint32_t value){
        return (value&(power|strobe|pls|reset|disable))==(power|strobe|u3);
    }
    static constexpr bool connected(uint32_t status){
        return (status&(power|3u|reset))==(power|3u) && (status&pls)<u3;
    }
    static constexpr bool root(uint64_t base,uint32_t cap,uint32_t ports,uint64_t physical){
        return cap>=32 && cap<=252 && !(cap&3) && (ports==1 || ports==2) &&
            (physical==base+cap+0x400 || (ports==2 && physical==base+cap+0x410));
    }
    // No additional transactions, timer or polling loop. Retry on the
    // existing host observation tick if IOPM was late or the node slept.
    template<class Service>
    static unsigned request(Service &s,unsigned long target,bool first){
        if(!target || target>32 || (!first && s.getPowerState()>=target))return 0;
        s.makeUsable();
        const auto normal=s.changePowerStateTo(target);
        const auto client=s.changePowerStateToPriv(target);
        return !normal && !client && s.getPowerState()>=target?2u:1u;
    }
};
}
