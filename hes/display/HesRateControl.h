// Request producers never enter the display gate and never write to DSI.
// Only the serialized display timer/after-latch path advances a selection.
#pragma once
#include "../daily/HesRefresh.h"
struct HesRateControl {
    unsigned posted=0,kept=0;
    uint64_t published=0;
    unsigned ticket=0,mode=0,saved=0,errors=0;
    uint64_t due=0,trial=0;
    bool reverted=false;
    uint64_t status()const{return __atomic_load_n(&published,__ATOMIC_ACQUIRE);}
    bool post(uint64_t hz){
        const auto s=status();
        if(!hes_valid_selection(hz) || !s || hes_rate_state(s)==HesRateDark)return false;
        // A repeated Apply cannot refresh the 12 s timer. Always let the
        // user leave a preview for Auto or a lower rate.
        if(hz>165 && hes_rate_state(s)==HesRateTrial)return false;
        unsigned old=__atomic_load_n(&posted,__ATOMIC_RELAXED);
        for(;;){
            unsigned serial=(old>>8)+1;
            if(serial>0xffffffu)serial=1;
            const unsigned next=(serial<<8)|unsigned(hz);
            if(__atomic_compare_exchange_n(&posted,&old,next,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED))return true;
        }
    }
    bool keep(uint64_t token){
        const auto s=status();
        if(!token || token!=hes_rate_ticket(s) || hes_rate_state(s)!=HesRateTrial ||
           token!=__atomic_load_n(&posted,__ATOMIC_ACQUIRE))return false;
        __atomic_store_n(&kept,unsigned(token),__ATOMIC_RELEASE);
        return true;
    }
    void rollback(){
        mode=saved;
        due=trial=0;
        reverted=true;
    }
    void off(){__atomic_store_n(&published,0ull,__ATOMIC_RELEASE);}
    template<class Runner>
    void update(uint64_t ms,bool dark,const Runner &r){
        const unsigned next=__atomic_load_n(&posted,__ATOMIC_ACQUIRE);
        if(next!=ticket){
            ticket=next;mode=ticket&255;
            // A producer can race publication of the first preview.
            // Treat a second unconfirmed high request as a cancellation.
            if(trial && mode>165 && mode!=saved){
                rollback();
            }else{
                trial=0;reverted=false;due=ms+3500;
                if(!mode){saved=0;due=0;}
            }
        }
        if(r.faults!=errors){
            errors=r.faults;
            if(mode){
                if(mode==saved)saved=0;
                rollback();
            }
        }
        if(trial){
            if(ms>=trial || dark)rollback();
            else if(__atomic_load_n(&kept,__ATOMIC_ACQUIRE)==ticket){
                saved=mode;trial=0;
            }
        }
        if(due){
            if(ms>=due || dark)rollback();
            else if(r.confirmed() && r.current==mode){
                due=0;
                if(mode>165 && saved!=mode)trial=ms+12000;
                else saved=mode;
            }
        }
        unsigned state=dark?HesRateDark:
            (r.recovering() || (reverted && r.busy()))?HesRateRestoring:
            !r.confirmed() && !r.busy()?HesRateUnconfirmed:
            (due || r.busy() || (mode && r.current!=mode))?HesRatePending:
            trial?HesRateTrial:reverted?HesRateReverted:HesRateReady;
        const unsigned seconds=trial?unsigned((trial-ms+999)/1000):0;
        const uint64_t s=(uint64_t(ticket)<<32)|(seconds<<24)|(state<<16)|
                         ((r.confirmed()?r.current:0u)<<8)|mode;
        if(status()!=s)__atomic_store_n(&published,s,__ATOMIC_RELEASE);
    }
};
