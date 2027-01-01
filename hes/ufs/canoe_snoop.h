// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace hesufs {
// Adapt the three dirty-line trials from ShengUfs/RootCommands.h. Only a
// dedicated, exclusively held HES root pool page is ever filled. The
// reference is a verified 4 KiB read from the same immutable extent.
struct RootSnoop {
    enum Mode : unsigned { Cold, Testing, Coherent, Explicit };
    unsigned state=Cold;
    unsigned mode() const {return __atomic_load_n(&state,__ATOMIC_ACQUIRE);}
    bool disable(){
        return __atomic_exchange_n(&state,unsigned(Explicit),__ATOMIC_ACQ_REL)!=Explicit;
    }
    template<class Trial> unsigned prove(Trial trial){
        unsigned expected=Cold;
        if(!__atomic_compare_exchange_n(&state,&expected,unsigned(Testing),false,
                                       __ATOMIC_ACQ_REL,__ATOMIC_RELAXED))return 0;
        const uint8_t masks[]={0x5a,0xa5,0x3c};
        unsigned result=1;
        for(unsigned i=0;i<3;i++){
            unsigned error=trial(masks[i]);
            if(error){result=10*(i+1)+error;break;}
        }
        expected=Testing;
        if(!__atomic_compare_exchange_n(&state,&expected,unsigned(result==1?Coherent:Explicit),
                                       false,__ATOMIC_RELEASE,__ATOMIC_RELAXED))return 2;
        return result;
    }
    // Differ on every byte, even for all-zero or repeating input. One page
    // per trial. Do not let the compiler substitute a cache-zero operation.
    static void dirty(uint8_t *target,const uint8_t *ref,uint8_t mask){
        auto *p=reinterpret_cast<volatile uint64_t *>(target);
        uint64_t pattern=uint64_t(mask)*0x0101010101010101ull;
        for(unsigned i=0;i<4096/8;i++){
            uint64_t word;
            __builtin_memcpy(&word,ref+8*i,8);
            p[i]=word^pattern;
        }
    }
};
} // namespace hesufs
