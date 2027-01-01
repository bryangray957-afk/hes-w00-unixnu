// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HesBulkAbi.h"
namespace hesusb {
// Keep 0xa0002000..0xa0003fff unmapped after EP0. Two independent,
// page-aligned USB buffers share one wired allocation with the ring/TRBs.
// There are no other data leaves, including in a 16 KiB VM kernel.
struct BulkPages {
    static constexpr unsigned first=4, count=2*HES_BULK_BLOCK/4096;
    static constexpr unsigned bus=0xa0000000u+4096*first;
    static constexpr unsigned bytes=(first+count)*4096;
    static constexpr unsigned last=0xa0000000u+bytes-1;
    static_assert(count==16 && !(bytes&16383) && !(bus&16383));
    uint8_t *data=nullptr;
    uint64_t pa[count]{};
    template<class M,class T,class Lease>
    bool prepare(M &mem,T &tables,Lease &lease,uintptr_t owner,uint64_t epoch,uint8_t *base){
        if(data || !base || (uintptr_t(base)&4095))return false;
        data=base+first*4096;
        for(unsigned i=0;i<count;i++){
            if(!mem.physical(data+4096*i,pa[i]) || pa[i]<0x80000000ULL ||
               (pa[i]&4095) || (pa[i]>>36) || !lease.available(owner,epoch,pa[i]))return false;
        }
        return tables.mapCoherentPages(bus,pa,count);
    }
    template<class M> bool verify(M &mem,const uint64_t (&fixed)[6]) const {
        if(!data || !fixed[5])return false;
        for(unsigned i=0;i<count;i++){
            uint64_t current=0;
            if(!mem.physical(data+4096*i,current) || current!=pa[i] ||
               current<0x80000000ULL || (current&4095) || (current>>36))return false;
            for(auto p:fixed)if(current==p)return false;
            for(unsigned j=0;j<i;j++)if(current==pa[j])return false;
        }
        return true;
    }
};
}
