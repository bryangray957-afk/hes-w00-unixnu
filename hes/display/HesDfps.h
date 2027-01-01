// HES HD224 runtime DFPS, driven strictly by the stock LP-mode DCS
// timing-switch-command sequences and stock TE-period verification.
// Only the serialized display work loop may call tick(); no blocking waits,
// no PLL/DSC/topology rewrite, no reset of a busy or unowned DSI host.
#pragma once
#include "hd224.h"

namespace hesdpu {
namespace dfps {
enum Phase : unsigned { Idle=0, Switching=1, Restoring=2, Backoff=3 };

template<class Bus, class Record, class Apply>
struct Runner {
    static constexpr unsigned confirmEdges=10; // two stock 5-TE windows
    static constexpr uint64_t timeoutMs=1500;
    unsigned high=0, current=0, target=0;
    Phase phase=Idle;
    uint64_t startMs=0, cooldownUntil=0;
    unsigned failures=0, changes=0, sent=0;
    bool enabled=false,writing=false;
    hd224::Pending packet{};
    hd224::RateWatch watch{};

    void enable(unsigned hz){
        high=hd224::expectedPackets(hz)?hz:0;
        enabled=high!=0;
        current=high;
        target=sent=0;
        writing=false;
        packet={};
        phase=Idle;
        watch.reset(0);
    }
    bool busy()const{return phase==Switching || phase==Restoring;}

    // Only the short DCS packet train owns the page. Verification by
    // TE can overlap a normal brightness, blank or wake request.
    bool ownsPage()const{return writing && (packet.bytes || sent);}
    static const unsigned *profile(unsigned hz){
        switch(hz){
        case 60:return hd60;
        case 90:return hd90;
        case 120:return hd120;
        case 165:return hd165;
        case 185:return hd185;
        case 240:return hd240;
        default:return nullptr;
        }
    }
    void backoff(uint64_t ms,Record rec,unsigned reason){
        ++failures;
        rec("DFPSBACK",reason,sent,current);
        phase=Backoff;writing=false;target=0;
        cooldownUntil=ms+(failures<10?failures:10)*3000ull;
    }
    void start(unsigned rate,Phase next,uint64_t ms){
        target=rate;phase=next;sent=0;startMs=ms;
        writing=true;packet={};watch.reset(rate);
    }
    // Never use the blocking boot sender on the display timer. A frame
    // may start after any short packet (HD224 status 0x5). Preserve the
    // next word and this sender's FIFO until DONE, even across ticks.
    void advance(Bus &bus,uint64_t ms,Record rec){
        const unsigned count=hd224::expectedPackets(target);
        const unsigned *words=profile(target);
        if(!count || !words){backoff(ms,rec,0x22);return;}
        unsigned budget=48; // at most 96 us of polling for the entire tick
        while(sent<count){
            if(packet.bytes){
                auto state=packet.finish(bus,unsigned(ms));
                while(state==hd224::Pending::Waiting && budget && bus.owned() &&
                      !(bus.read(8)&31u)){
                    --budget;bus.delayUs(2);
                    state=packet.finish(bus,unsigned(ms));
                }
                if(state==hd224::Pending::Waiting)return;
                if(state==hd224::Pending::Failed){backoff(ms,rec,0x21);return;}
                ++sent;
                continue;
            }
            if(ms<startMs || ms-startMs>timeoutMs){backoff(ms,rec,0x20);return;}
            if(!bus.owned() || (bus.read(8)&31u))return;
            const unsigned word[]={words[sent]|0x80000000u};
            if(hd224::send(bus,word,nullptr,&packet,unsigned(ms),true))++sent;
            else if(!packet.bytes){
                if(!packet.notIssued)backoff(ms,rec,0x21);
                return;
            }
        }
        writing=false;startMs=ms;
        rec("DFPS",target,sent,unsigned(phase));
        watch.reset(target);
    }
    void fail(Bus &bus,uint64_t ms,Record rec,unsigned reason){
        ++failures;
        start(current,Restoring,ms);
        advance(bus,ms,rec);
        rec("DFPSBACK",reason,sent,current);
    }
    // `quiet` comes from the existing HES_IDLE_REFRESH slow state: no touch,
    // presentation or flip for quietMs. Promotion uses the stock 60 Hz mode.
    bool tick(Bus &bus,uint64_t ms,bool quiet,Record rec,Apply apply){
        if(!enabled || !high)return false;
        if(phase==Backoff){
            if(ms<cooldownUntil || !bus.owned())return false;
            phase=Idle;
        }
        if(busy()){
            if(writing){
                // With no packet in flight we can yield an idle request
                // to input. Once started, complete the stock page reset
                // before allowing any other page-based command.
                if(!ownsPage() && phase==Switching && !quiet && target==60){
                    writing=false;target=0;phase=Idle;return false;
                }
                advance(bus,ms,rec);
                return true;
            }
            if(ms-startMs>timeoutMs){
                if(phase==Restoring){
                    // One restoration per attempt. Never loop on a dead TE.
                    ++failures;
                    phase=Backoff;
                    cooldownUntil=ms+30000;
                    target=0;
                    rec("DFPSBACK",0x13,0,current);
                    return false;
                }
                fail(bus,ms,rec,0x11);
                return true;
            }
            if(phase==Switching && !quiet && target==60 && current!=60){
                // Activity returned before the lower rate was confirmed.
                if(bus.owned()){fail(bus,ms,rec,0x12);return true;}
                return false;
            }
            if(!watch.observe(bus.stamp(),target) || watch.matched<confirmEdges)return false;
            if(phase==Switching){
                const unsigned from=current;
                current=target;
                ++changes;
                failures=0;
                target=0;
                phase=Idle;
                apply(current);
                rec("DFPSOK",from,current,changes);
            }else{
                phase=Idle;
                target=0;
                watch.reset(0);
                rec("DFPSREST",current,changes,failures);
            }
            return false;
        }
        if(phase!=Idle || !bus.owned())return false;
        const unsigned want=quiet?60u:high;
        if(want==current)return false;
        start(want,Switching,ms);
        advance(bus,ms,rec);
        return true;
    }
    void stop(Bus &bus,Record rec){
        if(!enabled || (current==high && !busy()) || !bus.owned())return;
        if(packet.bytes && packet.finish(bus,packet.since)==hd224::Pending::Waiting)return;
        const unsigned n=hd224::command(bus,high);
        rec("DFPSWAKE",n,current,high);
        if(n==hd224::expectedPackets(high))current=high;
        writing=false;phase=Idle;
        target=0;
        watch.reset(0);
    }
};
}
}
