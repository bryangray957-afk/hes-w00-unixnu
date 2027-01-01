// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HesUpstreamFanTrial.h"
#include "HesFanProto.h"

// The Board serializes every gate operation and transfer with the same lock.
// A second worker can latch the gate closed and perform independent shutdown.
// Once closed by uncertainty, this boot never rearms automatic output.
struct HesFanAutomaticGate {
    bool used=false, active=false, closed=false;
    bool stopping=false, backupRequested=false, backupTaken=false;
    uint32_t count=0;
    uint64_t refreshed=0, sampled=0, stopBegan=0;
    static constexpr uint64_t leaseMs=3000, sensorMs=1500;
    bool expired(uint64_t now)const {
        return active && (now<refreshed || now<sampled ||
            now-refreshed>=leaseMs || now-sampled>sensorMs);
    }
    bool update(uint64_t now,uint64_t sample,unsigned pct,bool opening=false) {
        if(closed || stopping || (!opening && !active) || (opening && active) ||
           now<sample || now-sample>sensorMs || pct<20 || pct>100 ||
           (used && (now<refreshed || sample<sampled)) || expired(now)) {
            if(active)closed=true;
            return false;
        }
        used=active=true;refreshed=now;sampled=sample;
        count=hes::chassis::plan(11,pct).value;
        return true;
    }
    void disarm(bool terminal,uint64_t now) {
        if(active) {stopping=true;stopBegan=now;}
        active=false;closed=closed||terminal;
    }
    void stopped(bool verified) {
        if(verified) {stopping=false;backupRequested=false;}
        else {closed=true;backupRequested=!backupTaken;}
    }
    bool takeBackup(uint64_t now) {
        if(backupTaken || (!backupRequested && !expired(now) &&
           !(active && closed) && !(stopping && (now<stopBegan || now-stopBegan>=250))))
            return false;
        disarm(true,now);backupTaken=true;backupRequested=false;
        return true;
    }
    bool allow(uint64_t now,hes_fan_hw_block block,uint8_t reg,unsigned value,unsigned bytes) {
        if(!used || block<0 || block>=HES_FAN_HW_BLOCKS)return false;
        if(expired(now))closed=true;
        // The four canonical shutdown readbacks remain available after expiry.
        if(bytes==1 && ((block==HES_FAN_HW_POWER_GPIO && reg==0x44 && value==0) ||
           (block==HES_FAN_HW_PWM_GPIO && reg==0x44 && value==2) ||
           (block==HES_FAN_HW_PWM && ((reg==0x43 && (value==0 || value==32)) ||
             (reg==0x46 && value==0x24) || (reg==0x47 && value==1)))))return true;
        if(closed || !active)return false;
        if(bytes==2)return block==HES_FAN_HW_PWM && reg==0x44 && value==count;
        if(bytes!=1 || value>255)return false;
        if(block==HES_FAN_HW_PWM)
            return (reg==0x41 && value==3) || (reg==0x42 && value==0x22) ||
                   (reg==0x46 && value==0xa4);
        const uint8_t fg[]={0,1,0,0,0,1,0x80};
        const uint8_t signal[]={1,1,5,0,2,2,0x80};
        const uint8_t power[]={1,1,5,0,0,2,0x80};
        if(reg<0x40 || reg>0x46)return false;
        const uint8_t *cfg=block==HES_FAN_HW_FG_GPIO?fg:
            block==HES_FAN_HW_PWM_GPIO?signal:power;
        return value==cfg[reg-0x40] ||
            (block==HES_FAN_HW_PWM_GPIO && reg==0x44 && value==0x82) ||
            (block==HES_FAN_HW_POWER_GPIO && reg==0x44 && value==0x80);
    }
};

struct HesFanAutomaticHooks {
    void *ctx;
    bool (*update)(void *,uint64_t,uint64_t,unsigned,bool);
    void (*disarm)(void *,bool);
    void (*stopped)(void *,bool);
    bool (*closed)(void *);
    int (*measure)(void *,bool);
};
class HesFanAutomaticPort:public HesUpstreamFanPort {
    const hes_fan_hw_io &transport;
    const HesFanAutomaticHooks &hooks;
public:
    HesFanAutomaticPort(const hes_fan_hw_io &io,const HesFanAutomaticHooks &h):
        HesUpstreamFanPort(io),transport(io),hooks(h){}
    bool update(uint64_t now,uint64_t sampled,unsigned pct,bool opening=false) {
        return hooks.update(hooks.ctx,now,sampled,pct,opening);
    }
    void disarm(bool terminal) { hooks.disarm(hooks.ctx,terminal); }
    bool closed() { return hooks.closed(hooks.ctx); }
    int measure(bool still=false) { return hooks.measure(hooks.ctx,still); }
    hes_fan_hw_stop_result stop() {
        hes_fan_hw_stop_result result{};hes_fan_hw_stop(&transport,&result);
        hooks.stopped(hooks.ctx,result.verified==HES_FAN_STOP_ALL);return result;
    }
};

// Uses the pinned Honor demand bands and GPIO/PWM transactions, with one
// explicit owner and terminal faults instead of the upstream retry policy.
// Display-off causes an observed shutdown; no inherited firmware fan is cut.
struct HesFanAutomatic {
    enum Fault:unsigned { Good,Entry,Temperature,Clock,Gate,Setup,Write,Feedback,Stall,Overspeed,Shutdown };
    enum Stop:unsigned { None,Cooled,Dark,Faulted };
    hes::chassis::Fan policy{};
    hes::chassis::Check check{};
    bool owns=false,on=false,seen=false,spinning=false;
    uint64_t previous=0,next=0,feedbackAt=0,settleUntil=0;
    unsigned target=0,duty=0,bad=0,verifiedOff=0,starts=0,stops=0;
    int rpm=-1,trim=0,stopError=0;
    Fault fault=Good,cause=Good;
    Stop stopped=None;
    void stop(HesFanAutomaticPort &port,Fault why,Stop reason) {
        if(!owns)return;
        port.disarm(why!=Good);
        const auto result=port.stop();
        stopError=result.error;verifiedOff=result.verified;
        if(result.verified!=HES_FAN_STOP_ALL) {
            port.disarm(true);fault=Shutdown;
        }else fault=why;
        cause=why;stopped=reason;++stops;
        owns=on=spinning=false;target=duty=bad=0;rpm=-1;trim=0;policy={};
    }
    void tick(HesFanAutomaticPort &port,uint64_t now,const hes_fan_thermal &thermal,bool dark) {
        if(fault!=Good)return;
        if(seen && now<previous) {
            if(owns)stop(port,Clock,Faulted);else fault=cause=Clock;
            return;
        }
        seen=true;previous=now;
        if(port.closed()) {
            if(owns)stop(port,Gate,Faulted);else fault=cause=Gate;
            return;
        }
        if(thermal.status!=HES_FAN_SENSOR_OK || now<thermal.sampled_ms ||
           now-thermal.sampled_ms>HesFanAutomaticGate::sensorMs ||
           thermal.hottest_mc < -40000 || thermal.hottest_mc>125000) {
            if(owns)stop(port,Temperature,Faulted);
            else {policy={};next=0;}
            return;
        }
        if(dark) {
            if(owns)stop(port,Good,Dark);
            policy={};next=0;return;
        }
        // A fresh sweep must reach the watchdog even between one-second
        // policy decisions; the two schedules can drift after tach capture.
        if(owns && !port.update(now,thermal.sampled_ms,duty)) {stop(port,Gate,Faulted);return;}
        if(now<next)return;
        next=now>UINT64_MAX-1000?UINT64_MAX:now+1000;
        const int temp=thermal.hottest_mc<0?0:thermal.hottest_mc/100;
        const unsigned want=policy.demand(temp);
        if(!want) {
            if(owns)stop(port,Good,Cooled);
            return;
        }
        using namespace hes::chassis;
        const bool changed=target!=want;
        if(!owns) {
            // Read-only identity/inherited-output/full-still-window preflight.
            // No gate/stop is armed for a refused firmware-owned rotor.
            if(!port.entryReady() || port.measure(true)!=0) {fault=cause=Entry;return;}
            const unsigned pct=stockPWM(want);
            if(!port.update(now,thermal.sampled_ms,pct,true)) {fault=cause=Gate;return;}
            owns=true;check={};verifiedOff=0;stopError=0;
            if(!port.start(pct,check)) {stop(port,Setup,Faulted);return;}
            on=true;target=policy.target=want;duty=pct;trim=0;bad=0;stopped=None;
            settleUntil=now+4000;feedbackAt=now+1000;++starts;return;
        }
        if(changed)trim=0;
        target=policy.target=want;
        if(now>=feedbackAt) {
            rpm=port.measure();feedbackAt=now+1000;
            if(rpm<0) {stop(port,Feedback,Faulted);return;}
            if(rpm>int(maxRPM+margin)) {stop(port,Overspeed,Faulted);return;}
            if(rpm<5300) {
                if((spinning || now>=settleUntil) && ++bad>=2) {stop(port,Stall,Faulted);return;}
            }else {
                spinning=true;bad=0;
                const int diff=changed?0:int(target)-rpm;
                if(diff>int(margin) && trim<12)trim+=2;
                else if(diff<-int(margin) && trim>-12)trim-=2;
            }
        }
        const int command=int(stockPWM(want))+trim;
        const unsigned pct=command<20?20:command>100?100:unsigned(command);
        if(!port.update(now,thermal.sampled_ms,pct)) {stop(port,Gate,Faulted);return;}
        if(pct!=duty) {
            if(!pulse(port,pct,&check)) {stop(port,Write,Faulted);return;}
            duty=pct;
        }
    }
};
