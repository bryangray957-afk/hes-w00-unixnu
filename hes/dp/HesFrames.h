// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
namespace hesdp {
// Virtual addresses only. Four pinned IOSurface mappings and a separate
// native display backing descriptor. Unpopulated leaves stay invalid.
struct Frames {
    static constexpr unsigned page=4096, direct=4, scratch=direct;
    static constexpr unsigned plane=64u<<20, linear=32u<<20;
    static constexpr unsigned bytes=direct*plane+linear;
    static constexpr unsigned maxPages=linear/page;
    static constexpr unsigned offset(unsigned slot){return slot*plane;}
    static constexpr unsigned limit(unsigned slot){return slot==scratch?linear:plane;}
    unsigned mapped[direct+1]{};
    unsigned showing=~0u,pending=~0u;
    bool failed=false;
    bool held(unsigned slot)const{return showing==slot || pending==slot;}
    template<class IO,class Reader>
    bool replace(IO &io,unsigned slot,uint64_t size,Reader segment){
        if(failed || slot>scratch || size>limit(slot) || held(slot))return false;
        const unsigned first=offset(slot)/page;
        unsigned n=0;
        bool ok=true;
        while(uint64_t(n)*page<size){
            const uint64_t remain=size-uint64_t(n)*page;
            uint64_t len=0,pa=segment(n,len);
            if(len>remain)len=remain;
            if(!pa || !len || (pa&(page-1)) || (len!=remain && (len&(page-1))) ||
               pa>=(1ull<<40) || len>(1ull<<40)-pa){ok=false;break;}
            for(uint64_t i=0;i<len;i+=page)io.leaf(first+n++,pa+i);
        }
        const unsigned high=n>mapped[slot]?n:mapped[slot];
        if(!ok)n=0;
        for(unsigned i=n;i<high;i++)io.leaf(first+i,0);
        if(high && !io.publish(first,high)){
            // This slot was neither pending nor current. Make it impossible
            // for a later flip to consume stale translations.
            failed=true;
            return false;
        }
        mapped[slot]=n;
        return ok;
    }
    bool valid(unsigned slot,unsigned w,unsigned h,uint32_t pitch,bool half)const{
        return slot<=scratch && !failed && pitch>=w*(half?8u:4u) && pitch<=65535 &&
            !(pitch&3u) && uint64_t(pitch)*h<=uint64_t(mapped[slot])*page;
    }
};
}
