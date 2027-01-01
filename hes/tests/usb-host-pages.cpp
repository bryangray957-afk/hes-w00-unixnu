// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../usb/HesHostPages.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
struct Memory {
    static inline uint8_t *blocks[4096]{};
    static inline unsigned n=0,stop=4096,cleaned=0;
    static inline bool duplicate=false;
    static constexpr uint64_t base=0x100000000ULL;
    static uint8_t *alloc(size_t bytes){
        assert(n<4096 && bytes==16384);
        if(n==stop)return nullptr;
        void *p=nullptr;
        assert(!posix_memalign(&p,16384,bytes));
        blocks[n++]=static_cast<uint8_t *>(p);
        return static_cast<uint8_t *>(p);
    }
    static uint64_t translate(uint8_t *p){
        for(unsigned i=0;i<n;i++){
            auto delta=uintptr_t(p)-uintptr_t(blocks[i]);
            if(delta<16384)return base+i*0x200000ULL+(duplicate?(delta&4095):delta);
        }
        assert(false);return 0;
    }
    static void clean(void *,size_t size){assert(size==4096);++cleaned;}
    static void release(void *p,size_t size){
        assert(p && size==16384);
        for(unsigned i=0;i<n;i++)if(blocks[i]==p){blocks[i]=nullptr;free(p);return;}
        assert(false);
    }
    static void reset(){for(auto p:blocks)assert(!p);n=0;cleaned=0;duplicate=false;stop=4096;}
};
using T=hesusb::HostPages<Memory>;
#ifndef HES_USB_ROLE_FIXTURE
int main(){
    for(unsigned shift:{12u,14u}){
        constexpr uint64_t start=0xfef04000ULL,end=0x140028000ULL,base=Memory::base;
        const unsigned missing=unsigned((base+0x700000)>>shift);
        T t;
        unsigned calls=0;
        assert(t.prepare(start,end,shift,[&](unsigned pn){
            ++calls;
            assert((uint64_t(pn)<<shift)>=start && (uint64_t(pn)<<shift)<end);
            return pn!=missing;
        }));
        assert(calls==(end-start)>>shift);
        assert(Memory::cleaned==t.used && Memory::n>1 && t.root()==base);
        assert(!t.descriptor(start-4096) && !t.descriptor(end));
        assert(!t.descriptor(0x0a600000) && !t.descriptor(0x15000000));
        unsigned count=0;
        for(uint64_t pa=start;pa<end;pa+=4096){
            auto d=t.descriptor(pa);
            const bool table=pa>=base && (pa-base)/T::block<Memory::n && (pa&(T::block-1))<16384;
            const bool expected=!table && (pa>>shift)!=missing;
            assert(!!d==expected);
            if(!d)continue;
            ++count;
            assert((d&3)==3?d==(pa|T::leaf):d==((pa&~(T::block-1))|(T::leaf&~2ULL)));
        }
        assert(count==t.mapped);
        assert(!t.prepare(start,end,shift,[](unsigned){return true;}));
        t.release();Memory::reset();
        for(unsigned limit:{0u,1u,2u}){
            Memory::stop=limit;
            assert(!t.prepare(start,end,shift,[](unsigned p){return p%128!=7;}));
            assert(!t.published);t.release();Memory::reset();
        }
        // More than two metadata chunks, with one hole in every block.
        const uint64_t span=1300*T::block;
        const unsigned per=unsigned(T::block>>shift);
        for(unsigned stop:{128u,129u,258u,4096u}){
            Memory::stop=stop;
            const bool ok=t.prepare(base,base+span,shift,[&](unsigned p){return p%per!=7;});
            assert(ok==(stop==4096) && t.published==ok);
            if(ok){
                assert(t.used>1300 && t.used<=T::limit);
                for(unsigned i=0;i<Memory::n;i++)for(unsigned j=0;j<4;j++)
                    assert(!t.descriptor(Memory::translate(Memory::blocks[i]+4096*j)));
                assert(t.descriptor(base+span-4096));
                assert(!t.descriptor(base+span-T::block+(7u<<shift)));
                assert(!t.descriptor(0x100000));
            }
            t.release();Memory::reset();
        }
        Memory::duplicate=true;
        assert(!t.prepare(start,end,shift,[](unsigned){return true;}));
        t.release();Memory::reset();
        assert(!t.prepare(start,end,shift,[](unsigned){return false;}));
        t.release();Memory::reset();
        assert(!t.prepare(start,end+1,shift,[](unsigned){return true;}));
        assert(!t.prepare(start,(1ULL<<36)+16384,shift,[](unsigned){return true;}));
        assert(!t.prepare(start,end,16,[](unsigned){return true;}));
    }
    puts("HES xHCI S1: VM4K/16K, >4GiB, excluded pages, block split, table exclusion, allocation rollback OK");
}
#endif
