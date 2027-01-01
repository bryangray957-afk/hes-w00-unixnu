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
    unsigned failures=0, changes=0, sent=0, faults=0;
    bool uncertain=false, restoreNeeded=false;
    bool confirmed()const{return enabled && !uncertain && !busy();}
    bool recovering()const{return restoreNeeded || phase==Restoring;}
    bool enabled=false,writing=false,cleanup=false,closing=false;
    uint64_t cleanupDue=0,fastUntil=0;
    // The latch and timer run on the same workloop. Charge both against
    // the same short poll window, even if more callbacks arrive this ms.
    uint64_t pollMs=0;
    unsigned pollsLeft=48;
    hd224::Pending packet{};
    hd224::RateWatch watch{};

    void enable(unsigned hz){
        const bool needsPage=ownsPage();
        high=hd224::expectedPackets(hz)?hz:0;
        enabled=high!=0;
        current=high;
        target=sent=0;
        // A stopped timer can resume while the last packet still owns
        // the host. Keep its FIFO until a real completion can retire it.
        cleanup=needsPage;uncertain=restoreNeeded=needsPage;
        writing=false;cleanupDue=fastUntil=0;
        if(!cleanup){packet={};closing=false;}
        phase=Idle;
        watch.reset(0);
    }
    bool busy()const{return cleanup || phase==Switching || phase==Restoring;}

    // Only the short DCS packet train owns the page. Verification by
    // TE can overlap a normal brightness, blank or wake request.
    bool ownsPage()const{return cleanup || packet.bytes || (writing && sent);}
    bool fast(uint64_t ms)const{
        return (writing && ms>=startMs && ms-startMs<120) ||
               (cleanup && ms>=cleanupDue && ms-startMs<120) ||
               (phase==Idle && ms<fastUntil);
    }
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
        ++failures;++faults;
        if(sent || packet.bytes || reason==0x21)uncertain=true;
        // A partial vendor train may already have changed panel timing.
        // Restore the last verified profile once, after the FIFO is idle.
        restoreNeeded=uncertain && phase!=Restoring;
        rec("DFPSBACK",reason,sent,current);
        cleanup=ownsPage() || reason==0x21;
        cleanupDue=ms;
        phase=Backoff;writing=false;target=0;
        cooldownUntil=ms+(failures<10?failures:10)*3000ull;
    }
    void closePage(Bus &bus,uint64_t ms){
        if(!cleanup || ms<cleanupDue || !bus.owned())return;
        if(packet.bytes){
            auto result=packet.finish(bus,unsigned(ms));
            if(result==hd224::Pending::Waiting)return;
            const bool pageDone=closing && result==hd224::Pending::Complete;
            closing=false;
            if(pageDone){cleanup=false;return;}
            if(result==hd224::Pending::Failed){cleanupDue=ms+500;return;}
        }
        if(bus.read(8)&31u)return;
        // Last command in every verified HD224 timing train.
        const unsigned page[]={0x801500feu};
        if(hd224::send(bus,page,nullptr,&packet,unsigned(ms),true))cleanup=false;
        closing=packet.bytes!=0;
    }
    void start(unsigned rate,Phase next,uint64_t ms){
        target=rate;phase=next;sent=0;startMs=ms;
        writing=true;closing=false;packet={};watch.reset(rate);
    }
    // Never use the blocking boot sender on the display timer. A frame
    // may start after any short packet (HD224 status 0x5). Preserve the
    // next word and this sender's FIFO until DONE, even across ticks.
    void advance(Bus &bus,uint64_t ms,Record rec){
        const unsigned count=hd224::expectedPackets(target);
        const unsigned *words=profile(target);
        if(!count || !words){backoff(ms,rec,0x22);return;}
        if(ms!=pollMs){pollMs=ms;pollsLeft=48;}
        while(sent<count){
            if(packet.bytes){
                auto state=packet.finish(bus,unsigned(ms));
                unsigned releasing=0;
                while(state==hd224::Pending::Waiting && pollsLeft &&
                      packet.since==unsigned(ms)){
                    --pollsLeft;bus.delayUs(2);
                    if(!bus.owned()){pollsLeft=0;return;}
                    // Observe DMA DONE even while the command engine is
                    // occupied. Only finish() may acknowledge or drain it.
                    if(!packet.ack){
                        const unsigned irq=bus.read(0x110);
                        if(irq&2u){pollsLeft=0;return;}
                        if(!(irq&1u))continue;
                    }
                    if(bus.read(8)&31u){
                        // DONE with a lingering MDP scan: allow a short
                        // release interval, then yield to the next tick.
                        if(++releasing==4){pollsLeft=0;return;}
                        continue;
                    }
                    state=packet.finish(bus,unsigned(ms));
                }
                if(state==hd224::Pending::Waiting)return;
                if(state==hd224::Pending::Failed){backoff(ms,rec,0x21);closePage(bus,ms);return;}
                ++sent;
                continue;
            }
            if(ms<startMs || ms-startMs>timeoutMs){backoff(ms,rec,0x20);closePage(bus,ms);return;}
            if(!bus.owned() || (bus.read(8)&31u))return;
            const unsigned word[]={words[sent]|0x80000000u};
            if(hd224::send(bus,word,nullptr,&packet,unsigned(ms),true))++sent;
            else if(!packet.bytes){
                if(!packet.notIssued){backoff(ms,rec,0x21);closePage(bus,ms);}
                return;
            }
        }
        writing=false;startMs=ms;uncertain=true;
        rec("DFPS",target,sent,unsigned(phase));
        watch.reset(target);
    }
    // A measured preview is still provisional. If its *return* train
    // fails, do not send the unconfirmed high profile again.
    unsigned recoveryRate(unsigned retained)const{
        return current<=165 || current==retained?current:profile(retained)?retained:high;
    }
    void fail(Bus &bus,uint64_t ms,Record rec,unsigned reason,unsigned retained){
        if(reason!=0x12){++failures;++faults;} // early input superseded idle
        start(recoveryRate(retained),Restoring,ms);
        advance(bus,ms,rec);
        rec("DFPSBACK",reason,sent,current);
    }
    // `quiet` comes from the existing HES_IDLE_REFRESH slow state: no touch,
    // presentation or flip for quietMs. Promotion uses the stock 60 Hz mode.
    bool tick(Bus &bus,uint64_t ms,bool quiet,Record rec,Apply apply,unsigned manual=0,bool dark=false,unsigned retained=0){
        const unsigned want=dark?60u:(manual && profile(manual))?manual:quiet?60u:high;
        if(cleanup){closePage(bus,ms);return true;}
        if(!enabled || !high)return false;
        if(phase==Backoff){
            if((!restoreNeeded && ms<cooldownUntil) || !bus.owned())return false;
            phase=Idle;
        }
        if(restoreNeeded && phase==Idle){
            if(!bus.owned() || (bus.read(8)&31u))return false;
            restoreNeeded=false;
            start(recoveryRate(retained),Restoring,ms);advance(bus,ms,rec);return true;
        }
        if(busy()){
            if(writing){
                // With no packet in flight we can yield an idle request
                // to input. Once started, complete the stock page reset
                // before allowing any other page-based command.
                if(!ownsPage() && phase==Switching && want!=60 && target==60){
                    writing=false;target=0;phase=Idle;return false;
                }
                advance(bus,ms,rec);
                return true;
            }
            if(ms-startMs>timeoutMs){
                if(phase==Restoring){
                    // One restoration per attempt. Never loop on a dead TE.
                    ++failures;++faults;uncertain=true;
                    phase=Backoff;
                    cooldownUntil=ms+30000;
                    target=0;
                    rec("DFPSBACK",0x13,0,current);
                    return false;
                }
                fail(bus,ms,rec,0x11,retained);
                return true;
            }
            if(phase==Switching && want!=60 && target==60 && current!=60){
                // Activity returned before the lower rate was confirmed.
                if(bus.owned()){fail(bus,ms,rec,0x12,retained);return true;}
                return false;
            }
            if(!watch.observe(bus.stamp(),target) || watch.matched<confirmEdges)return false;
            if(!bus.owned())return false;
            uncertain=false;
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
                if(current!=target){
                    current=target;
                    apply(current);
                }
                phase=Idle;
                target=0;
                watch.reset(0);
                rec("DFPSREST",current,changes,failures);
            }
            return false;
        }
        if(phase!=Idle)return false;
        if(want==current && !uncertain){fastUntil=0;return false;}
        if(want!=60 && !fastUntil)fastUntil=ms+120;
        if(!bus.owned() || (bus.read(8)&31u))return false;
        fastUntil=0;
        start(want,Switching,ms);
        advance(bus,ms,rec);
        return true;
    }
    void stop(Bus &bus,Record rec,uint64_t ms){
        if(!enabled || (current==high && phase==Idle && !ownsPage()) || !bus.owned())return;
        if(packet.bytes){
            cleanup=true;
            if(packet.finish(bus,unsigned(ms))==hd224::Pending::Waiting)return;
            closing=false;
        }
        if(bus.read(8)&31u)return;
        const unsigned n=hd224::command(bus,high);
        rec("DFPSWAKE",n,current,high);
        if(n==hd224::expectedPackets(high)){current=high;cleanup=closing=restoreNeeded=false;uncertain=true;}
        else if(n || ownsPage())cleanup=true;
        writing=false;phase=Idle;
        target=0;
        watch.reset(0);
    }
};
}
}
