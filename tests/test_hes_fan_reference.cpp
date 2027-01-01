// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "HesUpstreamFanTrial.h"
#include "HesFanTrialProto.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
struct Model {
    uint8_t regs[4][256]{};
    hes_fan_trial_gate gate{};
    unsigned calls=0,failAt=0,expireAt=0,writes=0,phase=0;
    uint64_t now=100;
    bool transfer(){++calls;if(calls==expireAt)now=10000;return calls!=failAt;}
    static int owner(void *ctx,hes_fan_hw_block,uint32_t *v){
        auto &m=*static_cast<Model*>(ctx);*v=0;return m.transfer()?0:-1;
    }
    static int read(void *ctx,hes_fan_hw_block b,uint8_t reg,uint8_t *v){
        auto &m=*static_cast<Model*>(ctx);*v=m.regs[b][reg];return m.transfer()?0:-1;
    }
    static int write(void *ctx,hes_fan_hw_block b,uint8_t reg,uint8_t v){
        auto &m=*static_cast<Model*>(ctx);const bool ok=m.transfer();
        if(!hes_fan_trial_write_allowed(&m.gate,m.now,b,reg,v,1))return -1;
        if(b==HES_FAN_HW_POWER_GPIO && reg==0x44 && v==0x80){
            assert(m.regs[HES_FAN_HW_POWER_GPIO][0x40]==1);
            assert(m.regs[HES_FAN_HW_POWER_GPIO][0x41]==1);
            assert(m.regs[HES_FAN_HW_POWER_GPIO][0x45]==2);
            assert(m.regs[HES_FAN_HW_PWM_GPIO][0x44]==0x82);
            assert(m.regs[HES_FAN_HW_PWM][0x46]==0x80);
            assert(m.regs[HES_FAN_HW_PWM][0x44]==(m.gate.pct==100?63:19));
            ++m.phase;
        }
        ++m.writes;
        m.regs[b][reg]=b==HES_FAN_HW_PWM && reg==0x46?uint8_t(v&0xdb):
            b==HES_FAN_HW_PWM && reg==0x47?0:v;
        return ok?0:-1; // A timed out write may have reached the PMIC.
    }
    static int pair(void *ctx,hes_fan_hw_block b,uint8_t reg,uint16_t v){
        auto &m=*static_cast<Model*>(ctx);const bool ok=m.transfer();
        if(!hes_fan_trial_write_allowed(&m.gate,m.now,b,reg,v,2))return -1;
        ++m.writes;m.regs[b][reg]=uint8_t(v);m.regs[b][reg+1]=uint8_t(v>>8);return ok?0:-1;
    }
    hes_fan_hw_io io(){return {this,owner,read,write,pair};}
    Model(){
        const uint8_t types[]={0x13,0x10,0x10,0x10},subs[]={0x0b,0x13,0x15,0x12};
        for(unsigned i=0;i<4;++i){regs[i][4]=types[i];regs[i][5]=subs[i];}
        const uint8_t handoff[]={2,0,4,0,0,1,0x80};
        memcpy(regs[HES_FAN_HW_POWER_GPIO]+0x40,handoff,7);
        regs[HES_FAN_HW_PWM_GPIO][0x44]=2;regs[HES_FAN_HW_PWM_GPIO][0x46]=0x80;
        regs[HES_FAN_HW_FG_GPIO][0x44]=1;regs[HES_FAN_HW_FG_GPIO][0x46]=0x80;
    }
};
static unsigned cycle(unsigned pct,unsigned fail=0,unsigned expire=0){
    Model m;auto io=m.io();HesUpstreamFanPort port(io);
    assert(port.entryReady() && !m.writes);
    m.calls=0;m.failAt=fail;m.expireAt=expire;
    assert(hes_fan_trial_begin_reference(&m.gate,m.now,pct));
    hes::chassis::Check check;const bool started=port.start(pct,check);
    if(!fail && !expire)assert(started && m.phase==1);
    const unsigned calls=m.calls;
    m.failAt=m.expireAt=0;hes_fan_trial_close(&m.gate);
    hes_fan_hw_stop_result stop{};assert(!hes_fan_hw_stop(&io,&stop));
    assert(stop.verified==HES_FAN_STOP_ALL);
    assert(m.regs[HES_FAN_HW_POWER_GPIO][0x44]==0 &&
           m.regs[HES_FAN_HW_PWM_GPIO][0x44]==2 && m.regs[HES_FAN_HW_PWM][0x46]==0);
    return calls;
}
int main(){
    for(unsigned pct:{30u,100u}){
        const auto n=cycle(pct);
        for(unsigned i=1;i<=n;++i){cycle(pct,i,0);cycle(pct,0,i);}
    }
    for(unsigned reg=0x40;reg<=0x46;++reg){
        Model m;m.regs[HES_FAN_HW_POWER_GPIO][reg]^=0x40;
        auto io=m.io();HesUpstreamFanPort p(io);assert(!p.entryReady() && !m.writes);
    }
    std::puts("HES reference fan: handoff, output order, every transfer fault and expiry passed");
}
