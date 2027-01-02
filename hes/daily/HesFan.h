// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
namespace hes { namespace chassis {
// GPIO numbers in the .117 pinctrl bindings are one-based. The two GPIO11
// pins are on different SPMI controllers. Only the fan has a power-off path.
enum Line : unsigned { Lamp,Power,Signal,Tach,Lpg,Count };
constexpr unsigned ppid[Count]={0x392,0x792,0x190,0x391,0x1eb};
constexpr unsigned bus(Line pin){return pin==Power?1:0;}
// HES .117 spmi-pmic-arb.ko, pmic_arb_init_apid_v8. The map uses
// global APIDs, owners are local to the bus. The last AP write owner
// supersedes an earlier mapping. Bit 31 describes IRQ routing only.
// Never return a foreign APID, even when the firmware has only one.
struct ApidSelection {
    unsigned apid=~0u, matches=0, owned=0;
    void consider(unsigned index,unsigned owner){
        ++matches;
        if(!(owner&7u)){apid=index;++owned;} // qcom,ee = 0 on both HES buses
    }
};
constexpr bool identity(Line line,unsigned type,unsigned sub){
    if(line==Lpg)return (type==0x13 || type==0x1e) && (sub==2 || sub==11 || sub==12 || sub==17);
    // LV/MV variants with at least two VIN choices.
    return line<Count && type==0x10 && sub>=0x11 && sub<=0x15;
}
constexpr bool writable(Line line,unsigned off){
    if(line==Lpg)return off>=0x41 && off<=0x47;
    if(line>=Count)return false;
    switch(off){
        case 0x40:case 0x41:case 0x42:case 0x43:case 0x44:case 0x46:return true;
        case 0x45:return line==Power || line==Signal;
        default:return false;
    }
}
// Preserve the first failed transfer even when shutdown also fails. No
// extra bus access for diagnostics and no retries of ambiguous writes.
struct Check {
    unsigned line=0,offset=0,step=0,want=0,got=0;
    bool fail(Line pin,unsigned off,unsigned stage,unsigned v=0,unsigned actual=0){
        if(!step){line=pin;offset=off;step=stage;want=v;got=actual;}
        return false;
    }
};
template<class Port> bool set(Port &p,Line line,uint8_t off,uint8_t val,uint8_t mask=255,
                              Check *check=nullptr,uint8_t verify=255){
    uint8_t old=0,post=0;
    if(!writable(line,off) || !p.read(line,off,old)){
        if(check)check->fail(line,off,1,val);
        return false;
    }
    const uint8_t v=(old&~mask)|(val&mask);
    if(old==v)return true;
    if(!p.write(line,off,v)){if(check)check->fail(line,off,2,v);return false;}
    if(!p.read(line,off,post)){if(check)check->fail(line,off,3,v);return false;}
    if((post^v)&mask&verify){if(check)check->fail(line,off,4,v,post);return false;}
    return true;
}
// HES .117 owns this one feedback pin as an input. A warm handoff can
// leave its inactive paired selector in DIG_OUT_SOURCE_CTL. That register
// selects an OUTPUT function. It is not an ownership bit for an input.
constexpr bool tachInput(unsigned sub,unsigned mode,unsigned src){
    return (mode&3u)==0 && (!(src&15u) || (sub==0x15 && (src&15u)==1u));
}
template<class Port> bool gpio(Port &p,Line line,Check *check=nullptr){
    const bool input=line==Tach;
    if(input){
        uint8_t mode,src,en;
        if(!p.read(Tach,0x46,en) || !p.read(Tach,0x40,mode) || !p.read(Tach,0x44,src) ||
           ((en&128) && !tachInput(p.subtype(Tach),mode,src)))return false;
        // Set input direction before bias and mux, including on a disabled
        // GPIO. Never enable an output or touch GPIO9 in the paired bank.
        if(!set(p,Tach,0x40,0,3,check))return false;
    }
    return line<Lpg &&
        set(p,line,0x41,1,7,check) && set(p,line,0x42,input?0:5,7,check) &&
        ((input || line==Lamp) || set(p,line,0x45,2,0x33,check)) &&
        set(p,line,0x43,0,0x87,check) &&
        set(p,line,0x44,line==Lamp?0x80:line==Signal?2:0,0x8f,check) &&
        set(p,line,0x40,input?0:1,3,check) && set(p,line,0x46,0x80,0x80,check);
}
// The board's light_en_hog powers the ADSP peripheral before enumeration.
// Never toggle it if already asserted. Setting this pin does not send color.
template<class Port> int light(Port &p,bool readOnly=false){
    uint8_t mode,src,en,vin;
    if(!p.identify(Lamp) || !p.read(Lamp,0x46,en) || !p.read(Lamp,0x40,mode) ||
        !p.read(Lamp,0x44,src) || !p.read(Lamp,0x41,vin))return -1;
    if(en&128){
        if((src&15) || (mode&3)>1)return -2;
        if((mode&3)==1 && (src&128))return (vin&7)==1?1:-2;
    }
    return !readOnly && gpio(p,Lamp)?2:-3;
}
struct LampPower {
    int result=0;
    unsigned failures=0,next=0;
    bool readOnly=false,done=false;
    template<class Port> bool sample(Port &p,unsigned sec){
        if(done || int32_t(sec-next)<0)return false;
        result=light(p,readOnly);
        // Only read-only failures can be replayed. A failed GPIO write
        // permits later confirmation, never a blind second write.
        if(result>0 || result==-2 || (result==-1 && !p.mayRetry(Lamp)))done=true;
        else{
            if(result==-3)readOnly=true;
            next=sec+(failures<3?(1u<<(failures*2)):60u);
            if(failures<3)++failures;
        }
        return true;
    }
};
constexpr unsigned startRPM=7000,minRPM=5800,maxRPM=13000,margin=250;
constexpr unsigned stockPWM(unsigned rpm){
    return rpm==0?0:rpm<=minRPM?20:rpm>=maxRPM?100:20+(rpm-minRPM)*80/(maxRPM-minRPM);
}
// Results of .117 lpg_calc_freq(40000 ns) for PWM index 3. Channel 3 has
// no tri-led mask. The sync register is a strobe, never read it back.
struct Pwm {
    uint8_t size,prediv;
    uint16_t value;
};
constexpr Pwm plan(unsigned sub,unsigned pct){
    unsigned width=sub==12?1024:64;
    return {uint8_t(sub==12?0x24:sub==11?3:sub==2?0x33:0x13),uint8_t(sub==12?0x20:0x22),
            uint16_t(pct<100?pct*width/100:width-1)};
}
template<class Port> bool pulse(Port &p,unsigned pct,Check *check=nullptr){
    const unsigned sub=p.subtype(Lpg);
    if((pct && pct<20) || pct>100 || !identity(Lpg,0x13,sub))return false;
    const auto wave=plan(sub,pct);
    if(!set(p,Lpg,0x43,32,32,check))return false;
    auto duty=[&](unsigned stage){
        if(p.pair(wave.value))return true;
        if(check)check->fail(Lpg,0x44,stage,wave.value);
        return false;
    };
    // .117 lpg_apply latches the pair before and after enabling output.
    bool ok=!pct || (set(p,Lpg,0x41,wave.size,255,check) &&
                     set(p,Lpg,0x42,wave.prediv,255,check) && duty(5));
    // .117 lpg_pwm_get_state reads only bit 7 for enable. HES PWM-only
    // subtype 0x0b reads back 0x80 after 0xa4 on the live sample. Keep
    // the stock write and reject any unexpected ramp or reserved bits.
    // Require the programmed duty too, before the GPIO supply can turn on.
    if(ok)ok=set(p,Lpg,0x46,pct?0xa4:0x24,255,check,sub==11?0xdb:0xff) &&
             (!pct || duty(6));
    if(ok && !p.write(Lpg,0x47,1)){
        if(check)check->fail(Lpg,0x47,7,1);
        ok=false;
    }
    if(!set(p,Lpg,0x43,0,32,check) || !ok)return false;
    if(pct && sub==11){
        uint8_t actual=0;
        if(!p.read(Lpg,0x44,actual)){
            if(check)check->fail(Lpg,0x44,3,wave.value);
            return false;
        }
        // PWM_SIZE_SELECT = 0, six valid bits, no active LUT.
        if(actual!=wave.value){
            if(check)check->fail(Lpg,0x44,4,wave.value,actual);
            return false;
        }
    }
    return true;
}
// A sample is useful only if the sleep intervals allow the shortest valid
// pulses to be seen. The HES tachometer supplies two rising edges per turn.
// Internal only. A missed try-lock submitted no SPMI read.
constexpr int tachBusy=-2;
struct Capture {
    uint64_t last=0,previous=0,observed=0,first=0;
    unsigned periods=0;
    bool high=false,valid=true,started=false,broken=false,missed=false;
    static constexpr unsigned length=27500;
    bool add(uint64_t us,bool level){
        if(!started)first=us;
        if(started && us<=previous){valid=false;return false;}
        if(started && us-previous>720){
            // Scheduler latency may hide full turns. Discard that interval
            // and reacquire an edge. Never count the hole as a slow pulse.
            last=0;
            broken=true;
        }else if(started && level && !high){
            const uint64_t edge=previous+(us-previous)/2;
            if(last){
                if(edge<=last || edge-last<1400 || edge-last>length || observed>length-(edge-last)){
                    valid=false;
                    return false;
                }
                observed+=edge-last;
                ++periods;
            }
            last=edge;
        }
        high=level;previous=us;started=true;
        return periods<4;
    }
    // -1 means missing timing evidence. Zero requires a complete window.
    int rpm(bool full)const{
        if(!valid)return -1;
        if(periods<2 || !observed){
            if(missed)return tachBusy;
            return full && started && !broken && previous-first>=length-720?0:-1;
        }
        const uint64_t value=30000000ull*periods/observed;
        return value>20000?-1:int(value);
    }
};
enum Fault: unsigned { Good,Route,Busy,Setup,Write,Feedback,Stopped,Overspeed,Stale,LostControl };
struct Fan {
    unsigned target=0,duty=0,warm=0,cool=0,missed=0,bad=0,next=0,prior=0;
    int rpm=-1,peak=-1,trim=0;
    unsigned bestRpm=0; // confirmed by a complete, in-range tachometer sample
    Fault fault=Good,cause=Good;
    Check check{};
    unsigned shutdownErrors=0;
    unsigned route=0,attempts=0,retryAt=0;
    unsigned contention=0,pauses=0;
    bool paused=false,spinning=false;
    unsigned settleUntil=0;
    static constexpr unsigned maxAttempts=4;
    bool owns=false,on=false,retryable=false;
    // The Android PID starts from a linear PWM estimate. Use its limits and
    // deadband but derive demand from the SoC peak available in this OS.
    unsigned demand(int t){
        if(t<0){
            warm=cool=0;
            if(++missed>=3)return 0;
            return target;
        }
        missed=0;
        if(t>=545){if(warm<3)++warm;}else warm=0;
        if(t<485){if(cool<12)++cool;}else cool=0;
        if(cool>=12 || (!target && t<650 && warm<3))return 0;
        if(t>=745 || (target>=12400 && t>=700))return 12400;
        if(t>=650 || (target>=9800 && t>=610))return 9800;
        return startRPM;
    }
    template<class Port> bool idle(Port &p){
        for(unsigned i=Power;i<Count;i++){
            route=i;
            if(!p.identify(Line(i))){fault=Route;return false;}
        }
        uint8_t ctrl=0,src=0,mode=0,en=0;
        if(!p.read(Lpg,0x46,ctrl)){fault=Route;return false;}
        if(ctrl&0x80){fault=Busy;return false;}
        for(unsigned i=Power;i<Lpg;i++){
            route=i;
            Line pin=Line(i);
            if(!p.read(pin,0x46,en) || !p.read(pin,0x40,mode) || !p.read(pin,0x44,src)){
                fault=Route;return false;
            }
            if(!(en&128))continue;
            if(i==Tach){
                if(tachInput(p.subtype(Tach),mode,src))continue;
                fault=Busy;return false;
            }
            if((mode&3)>1 ||
               ((src&15) && !(i==Signal && (src&15)==2)) ||
               (i==Power && (mode&3)==1 && (src&128))){
                fault=Busy;return false;
            }
        }
        return true;
    }
    template<class Port> void stop(Port &p,Fault why){
        cause=why;
        if(owns){
            // Do not remove an already running firmware fan on entry.
            const bool cut=set(p,Power,0x44,0,0x8f,&check);
            const bool low=set(p,Signal,0x44,2,0x8f,&check);
            const bool disabled=pulse(p,0,&check);
            shutdownErrors=unsigned(!cut) | (unsigned(!low)<<1) | (unsigned(!disabled)<<2);
            if(shutdownErrors)why=LostControl;
        }
        on=false;owns=false;paused=false;next=target=duty=warm=cool=bad=contention=0;trim=0;
        if(why==Good)rpm=-1;
        fault=why;
    }
    template<class Port> void tick(Port &p,unsigned sec,unsigned sample,
                                   unsigned manualMode=0,unsigned manualPct=0){
        peak=(sample && sample!=prior && (sample&4095)>0 && (sample&4095)<=1251)?
            int(sample&4095)-1:-1;
        prior=sample;
        if(paused){
            // Recover only a clean shutdown caused purely by contention.
            // Re-verify owners, GPIOs and PWM, then require a full window
            // with zero tach edges. The normal start also checks idle().
            if(peak<0 || int32_t(sec-retryAt)<0)return;
            retryAt=sec+5;
            if(fault!=Feedback || shutdownErrors || on || owns){paused=false;return;}
            if(!idle(p)){
                if(fault==Route && p.mayRetry(Line(route)))fault=Feedback;
                else paused=false;
                return;
            }
            uint8_t power=0,signal=0;
            if(!p.read(Power,0x44,power) || !p.read(Signal,0x44,signal))return;
            if((power&0x8f) || (signal&0x8f)!=2){paused=false;fault=LostControl;return;}
            if(p.measure(true)!=0)return;
            fault=Good;paused=false;route=0;rpm=-1;
        }
        // User explicitly requesting 0% in manual mode may clear a stopped
        // recoverable runtime fault so manual testing can be retried cleanly.
        if(manualMode==1 && manualPct==0 && !on && !owns &&
           (fault==Stopped || fault==Feedback || fault==Overspeed || fault==Stale)){
            fault=Good;
            bad=0;
            rpm=-1;
        }
        // A bus arbiter can be busy during startup. Only an entirely
        // read-only preflight may be repeated. Recheck *all* owners, IDs
        // and outputs each time. A setup or runtime fault stays latched.
        const bool retry=fault==Route && !owns && !on && retryable && attempts<maxAttempts;
        if(fault!=Good && fault!=Stale && !retry)return;
        if(fault==Stale && peak<0 && manualMode!=1)return;
        unsigned want=0;
        unsigned directPct=0;
        if(manualMode==1){
            if(peak>=745){
                want=12400; // hard thermal safety override
                directPct=0;
            }else if(manualPct==0){
                want=0;
                directPct=0;
            }else if(manualPct>=20 && manualPct<=100){
                want=minRPM+(manualPct-20u)*(maxRPM-minRPM)/80u;
                directPct=manualPct;
            }
        }else{
            want=demand(peak);
        }
        if(retry && (!want || int32_t(sec-retryAt)<0))return;
        fault=Good;
        if(!want){
            if(on)stop(p,(manualMode!=1 && missed>=3)?Stale:Good);
            return;
        }
        if(!on){
            retryable=false;
            if(!idle(p)){
                if(fault==Route){
                    retryAt=sec+(3u<<attempts);
                    ++attempts;
                    retryable=attempts<maxAttempts && p.mayRetry(Line(route));
                }
                return;
            }
            route=attempts=retryAt=0;
            check={};cause=Good;shutdownErrors=0;
            if(!gpio(p,Power,&check)){cause=fault=Setup;return;}
            owns=true;
            if(!gpio(p,Tach,&check) || !gpio(p,Signal,&check)){stop(p,Setup);return;}
        }
        // A fluctuating thermal band must not keep postponing feedback.
        const bool changed=target!=want || (directPct && duty!=directPct);
        if(changed){
            target=want;trim=0;
            if(!on || int32_t(next-sec)>1)next=sec+1;
        }
        if(on && int32_t(sec-next)>=0){
            const int measured=p.measure();
            if(measured==tachBusy){
                rpm=-1;
                next=sec+1;
                if(bad || ++contention>=2){
                    const bool onlyBusy=!bad;
                    stop(p,Feedback);
                    if(onlyBusy && fault==Feedback && pauses<2){
                        paused=true;retryAt=sec+5;++pauses;
                    }
                }
                return;
            }
            contention=0;
            rpm=measured;
            next=sec+(directPct?2u:6u);
            if(rpm<5300 || rpm>int(maxRPM+margin)){
                // A cold rotor may need several turns. Sample each second
                // during run-up. Never defer a bus fault or overspeed, and
                // never restart this grace period on a new thermal target.
                if(!spinning && !bad && rpm>=0 && rpm<5300 && int32_t(sec-settleUntil)<0){
                    next=sec+1;
                }else if(++bad>=2){stop(p,rpm<0?Feedback:rpm<5300?Stopped:Overspeed);return;}
                next=sec+1;
                if(rpm>int(maxRPM+margin))trim=-12;
            }else{
                spinning=true;
                if(unsigned(rpm)>bestRpm)bestRpm=unsigned(rpm);
                bad=0;
                if(changed)next=sec+1;
                if(!directPct){
                    const int diff=changed?0:int(target)-rpm;
                    if(diff>int(margin) && trim<12)trim+=2;
                    else if(diff<-int(margin) && trim>-12)trim-=2;
                }
            }
        }
        int command=directPct?int(directPct):(int(stockPWM(target))+trim);
        const unsigned pct=command<20?20:command>100?100:unsigned(command);
        if(duty==pct)return;
        if(!pulse(p,pct,&check) || (!on && (!set(p,Signal,0x44,0x82,0x8f,&check) ||
                                           !set(p,Power,0x44,0x80,0x8f,&check)))){
            stop(p,Write);return;
        }
        if(!on){spinning=false;settleUntil=sec+4;}
        on=true;duty=pct;
    }
};
} }
