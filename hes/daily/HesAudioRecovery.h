// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
namespace hes { namespace pcm {
// GLINK holds the registered context for the lifetime of the boot. A failed
// thread allocation or an absent ADSP creates no graph, rings or HAL object.
struct Launch {
    enum : unsigned { Waiting, Probing, Committed };
    unsigned state=Waiting;
    bool claim(){
        unsigned expected=Waiting;
        return __atomic_compare_exchange_n(&state,&expected,Probing,false,
                                            __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
    void release(){
        unsigned expected=Probing;
        (void)__atomic_compare_exchange_n(&state,&expected,Waiting,false,
                                          __ATOMIC_RELEASE,__ATOMIC_RELAXED);
    }
    void commit(){__atomic_store_n(&state,unsigned(Committed),__ATOMIC_RELEASE);}
};
// Only failures known to precede registerService() are recoverable. The
// provider tears down the failed object before reporting -1 or -2.
template<class Try,class Sleep> bool publish(Try start,Sleep sleep){
    constexpr unsigned delay[]={50,250,1000};
    for(unsigned n=0;;++n){
        const int result=start();
        if(result==1)return true;
        if((result!=-1 && result!=-2) || n==3)return false;
        sleep(delay[n]);
    }
}
} }
