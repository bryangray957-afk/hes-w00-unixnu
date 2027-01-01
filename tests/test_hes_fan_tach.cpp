// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "HesFanTach.h"
#include <cassert>
#include <cstdio>
struct Pin {
    uint64_t us=100000, start=us;
    unsigned reads=0, failAt=0, holeAt=0, regressAt=0;
    bool moving=false;
    HesFanTachReadout sample(bool still=false) {
        return hes_fan_tach_gpio_capture([&](unsigned reg,uint8_t &value){
            ++reads;
            assert(reg==0x10); // 0x08 may change independently of the rotor.
            if(reads==failAt)return false;
            if(reads==regressAt)us=start-1;
            if(reads==holeAt)us+=30000;
            value=reg==8?uint8_t(reads&1):uint8_t(moving && (((us-start)/2000)&1));
            return true;
        },[&]{return us;},[&](unsigned delay){us+=delay;},still);
    }
};
int main(){
    Pin stopped; auto a=stopped.sample(true);
    assert(a.rpm==0 && a.periods==0 && a.elapsed_us>=27500);
    Pin turning;turning.moving=true;auto b=turning.sample();
    assert(b.rpm>7100 && b.rpm<7900 && b.periods>=2);
    Pin foreign;foreign.moving=true;assert(foreign.sample(true).rpm<0);
    Pin failed;failed.moving=true;failed.failAt=60;assert(failed.sample().rpm<0);
    Pin hole;hole.moving=true;hole.holeAt=25;assert(hole.sample().rpm<0);
    Pin rollback;rollback.regressAt=25;assert(rollback.sample().rpm<0);
    std::puts("HES fan RT adapter tests passed");
}
