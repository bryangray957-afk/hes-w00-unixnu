// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "HesFanAutomatic.h"
#include <cassert>
#include <cstdio>
#include <cstring>

struct Model {
    uint8_t regs[4][256]{};
    HesFanAutomaticGate gate{};
    unsigned calls=0,failAt=0,expireAt=0,writes=0,reads=0,enabled=0;
    uint64_t now=100;
    int measured=7000,baseline=0;
    bool wrongOwner=false,stopFailure=false;
    Model() {
        const uint8_t types[]={0x13,0x10,0x10,0x10},subs[]={11,0x13,0x15,0x12};
        for(unsigned i=0;i<4;i++){regs[i][4]=types[i];regs[i][5]=subs[i];}
        const uint8_t power[]={2,0,4,0,0,1,0x80};
        memcpy(regs[3]+0x40,power,7);
        regs[1][0x44]=2;regs[1][0x46]=0x80;
        regs[2][0x44]=1;regs[2][0x46]=0x80;
    }
    bool step() {
        ++calls;
        if(calls==expireAt){gate.disarm(true,now);}
        return calls!=failAt;
    }
    static int owner(void *ctx,hes_fan_hw_block,uint32_t *out) {
        auto &m=*static_cast<Model *>(ctx);*out=m.wrongOwner?1:0;return m.step()?0:-1;
    }
    static int read(void *ctx,hes_fan_hw_block b,uint8_t reg,uint8_t *out) {
        auto &m=*static_cast<Model *>(ctx);m.reads++;*out=m.regs[b][reg];
        if(m.stopFailure && m.gate.used && !m.gate.active && reg==0x44)return -1;
        return m.step()?0:-1;
    }
    static int write(void *ctx,hes_fan_hw_block b,uint8_t reg,uint8_t value) {
        auto &m=*static_cast<Model *>(ctx);const bool ok=m.step();
        if(!m.gate.allow(m.now,b,reg,value,1))return -1;
        if(b==3 && reg==0x44 && value==0x80) {
            assert(m.regs[1][0x44]==0x82 && m.regs[0][0x46]==0x80);
            assert(m.regs[0][0x44]==m.gate.count);
            assert(m.regs[3][0x40]==1 && m.regs[3][0x41]==1 && m.regs[3][0x45]==2);
            ++m.enabled;
        }
        ++m.writes;
        m.regs[b][reg]=b==0 && reg==0x46?uint8_t(value&0xdb):
            b==0 && reg==0x47?0:value;
        return ok?0:-1; // a timed out write may still have applied
    }
    static int pair(void *ctx,hes_fan_hw_block b,uint8_t reg,uint16_t value) {
        auto &m=*static_cast<Model *>(ctx);const bool ok=m.step();
        if(!m.gate.allow(m.now,b,reg,value,2))return -1;
        m.regs[b][reg]=uint8_t(value);m.regs[b][reg+1]=uint8_t(value>>8);++m.writes;
        return ok?0:-1;
    }
    static bool update(void *ctx,uint64_t,uint64_t sampled,unsigned pct,bool opening) {
        auto &m=*static_cast<Model *>(ctx);return m.gate.update(m.now,sampled,pct,opening);
    }
    static void disarm(void *ctx,bool terminal) {
        auto &m=*static_cast<Model *>(ctx);m.gate.disarm(terminal,m.now);
    }
    static void stopped(void *ctx,bool verified) {static_cast<Model *>(ctx)->gate.stopped(verified);}
    static bool closed(void *ctx) {return static_cast<Model *>(ctx)->gate.closed;}
    static int measure(void *ctx,bool still) {
        auto &m=*static_cast<Model *>(ctx);
        return still?m.baseline:m.measured;
    }
    hes_fan_hw_io io(){return {this,owner,read,write,pair};}
    HesFanAutomaticHooks hooks(){return {this,update,disarm,stopped,closed,measure};}
    bool off()const {return !regs[3][0x44] && regs[1][0x44]==2 &&
        !(regs[0][0x46]&0x80) && !regs[0][0x43];}
};
struct Fixture {
    Model m;
    hes_fan_hw_io io=m.io();
    HesFanAutomaticHooks hooks=m.hooks();
    HesFanAutomaticPort port{io,hooks};
    HesFanAutomatic controller;
    void tick(int mc=65000,bool dark=false,int age=0) {
        hes_fan_thermal t{HES_FAN_SENSOR_OK,mc,m.now-static_cast<unsigned>(age)};
        controller.tick(port,m.now,t,dark);
    }
    void advance(int mc=65000,bool dark=false) {m.now+=1000;tick(mc,dark);}
};
static void thermal_and_feedback() {
    Fixture f;
    f.tick(40000);assert(!f.m.writes && !f.controller.owns);
    f.advance(55000);f.advance(55000);assert(!f.m.writes);
    f.advance(55000);assert(f.controller.on && f.controller.target==7000 && f.m.enabled==1);
    f.m.measured=7000;f.advance(55000);assert(f.controller.trim==0);
    f.m.measured=6500;f.advance(55000);assert(f.controller.trim==2);
    for(unsigned i=0;i<10;i++)f.advance(55000);
    assert(f.controller.trim==12);
    f.m.measured=7500;for(unsigned i=0;i<12;i++)f.advance(55000);
    assert(f.controller.trim==-12);
    f.m.measured=9800;f.advance(65000);assert(f.controller.target==9800 && !f.controller.trim);
    f.m.measured=12400;f.advance(75000);assert(f.controller.target==12400);
    f.m.measured=7000;
    for(unsigned i=0;i<11;i++) {f.advance(40000);assert(f.controller.on);}
    f.advance(40000);assert(!f.controller.on && f.m.off());
    assert(f.controller.stopped==HesFanAutomatic::Cooled && f.controller.verifiedOff==15);
    f.advance(65000);assert(f.controller.on && f.m.enabled==2);
    f.m.now+=20;f.tick(65000,true);assert(!f.controller.on && f.m.off());
    assert(f.controller.stopped==HesFanAutomatic::Dark);
    f.advance(65000);assert(f.controller.on && f.m.enabled==3);
    f.controller.stop(f.port,HesFanAutomatic::Good,HesFanAutomatic::Cooled);
}
static unsigned run_start(unsigned fail=0,unsigned expiry=0) {
    Fixture f;f.m.failAt=fail;f.m.expireAt=expiry;f.tick();
    const unsigned calls=f.m.calls;
    f.m.failAt=f.m.expireAt=0;
    if(f.controller.owns)f.controller.stop(f.port,HesFanAutomatic::Good,HesFanAutomatic::Cooled);
    if(f.m.gate.used)assert(f.m.off());
    const unsigned enabled=f.m.enabled;
    if(f.controller.fault!=HesFanAutomatic::Good) {
        for(unsigned i=0;i<10;i++)f.advance();
        assert(f.m.enabled==enabled);
    }
    return calls;
}
static void faults_and_watchdog() {
    const unsigned calls=run_start();
    for(unsigned i=1;i<=calls;i++){run_start(i,0);run_start(0,i);}
    for(unsigned kind=0;kind<7;kind++) {
        Fixture f;f.tick();assert(f.controller.on);
        if(kind==0){f.m.now+=1501;f.tick(65000,false,1501);}
        if(kind==1){f.m.now--;f.tick();}
        if(kind==2){f.m.measured=-1;f.advance();}
        if(kind==3){f.m.measured=13251;f.advance();}
        if(kind==4){f.m.measured=0;for(unsigned i=0;i<5;i++)f.advance();}
        if(kind==5){f.m.stopFailure=true;f.m.now+=20;f.tick(65000,true);}
        if(kind==6){
            // The owner stalls; the independent worker closes the same
            // gate and uses the real hardware shutdown routine.
            f.m.now+=3000;assert(f.m.gate.takeBackup(f.m.now));
            hes_fan_hw_stop_result off{};hes_fan_hw_stop(&f.io,&off);assert(off.verified==15);
            f.tick();
        }
        assert(!f.controller.owns && f.controller.fault!=HesFanAutomatic::Good);
        if(kind!=5)assert(f.m.off() && f.controller.verifiedOff==15);
        else assert(f.controller.fault==HesFanAutomatic::Shutdown && f.m.gate.closed);
        const unsigned enabled=f.m.enabled;
        f.m.stopFailure=false;for(unsigned i=0;i<10;i++)f.advance();
        assert(f.m.enabled==enabled);
    }
    for(unsigned kind=0;kind<5;kind++) {
        Fixture f;
        if(kind==0)f.m.wrongOwner=true;
        if(kind==1)f.m.baseline=-1;
        if(kind==2)f.m.baseline=7000;
        if(kind==3)f.m.regs[0][0x46]=0x80;
        if(kind==4)f.m.regs[3][0x4a]=1;
        f.tick();assert(!f.m.writes && !f.m.gate.used && !f.controller.owns);
    }
    printf("Automatic fan: thermal bands, feedback trim, cooling/dark restart, %u start transfer failures and %u gate closures, terminal faults and independent shutdown passed\n",calls,calls);
}
static void warm_reset_and_shutdown_deadline() {
    Fixture f;f.tick(55000);f.advance(55000);
    assert(!f.controller.on);
    hes_fan_thermal invalid{HES_FAN_SENSOR_ERROR,55000,f.m.now};
    f.controller.tick(f.port,f.m.now,invalid,false);
    f.advance(55000);f.advance(55000);assert(!f.controller.on);
    f.advance(55000);assert(f.controller.on);
    f.port.disarm(false);assert(!f.m.gate.takeBackup(f.m.now+249));
    assert(f.m.gate.takeBackup(f.m.now+250));
    assert(!f.m.gate.takeBackup(f.m.now+1000));
    f.m.now+=250;const auto off=f.port.stop();assert(off.verified==15);
    f.tick();assert(f.controller.fault==HesFanAutomatic::Gate);
}
int main() {thermal_and_feedback();faults_and_watchdog();warm_reset_and_shutdown_deadline();}
