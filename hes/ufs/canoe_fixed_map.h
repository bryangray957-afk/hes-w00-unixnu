#pragma once
#include <stdint.h>
namespace hesufs {
// Installed once, before the S1 switch, never while an I/O can be live.
// Each 256 KiB stage appears contiguous to the controller even if fragmented
// in RAM. Keep every original client IOVA and the MSI page untouched.
template<class C> struct FixedMap {
    static constexpr unsigned leaf=9, leaves=(C::count*C::prdPages+511)/512, total=leaf+leaves;
    static constexpr unsigned index=(C::bus>>21)&511;
    static constexpr unsigned mapped=C::count*C::prdPages;
    static_assert(index+leaves<=512 && mapped<=leaves*512);
    static_assert(!(C::bus&0x1fffffull));
    template<class Pages>
    static bool install(volatile uint64_t *table,uint64_t root,uint64_t base,
                        uint64_t rings,unsigned ringBytes,Pages lookup){
        if(!table || !root || (root&4095) || root>(1ull<<36)-total*4096 ||
           !rings || rings>=(1ull<<36) || ringBytes!=32768)return false;
        auto dir=table+2*512+index;
        auto pte=table+leaf*512;
        for(unsigned i=0;i<leaves;++i)if(dir[i])return false;
        for(unsigned i=0;i<leaves*512;++i)if(pte[i])return false;
        for(unsigned i=0;i<mapped;++i){
            uint64_t p=lookup(i/C::prdPages,i%C::prdPages);
            if(p<0x80000000ull || p>=(1ull<<36) || (p&4095) ||
               (p>=base && p<base+524288) || (p>=root && p<root+total*4096) ||
               (p>=rings && p<rings+ringBytes))return false;
            const uint64_t entry=p|(3ull<<53)|0xf47;
            for(unsigned j=0;j<i;++j)if(pte[j]==entry)return false;
            pte[i]=entry;
        }
        // The directory is not reachable by the controller yet. Only
        // present the leaves once every mapping has passed validation.
        for(unsigned i=0;i<leaves;++i)dir[i]=(root+(leaf+i)*4096)|3ull;
        return true;
    }
};
}
