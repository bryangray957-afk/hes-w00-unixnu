// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace heswifi {
// The caller owns pinned Normal-NC backing memory and holds its mutex.
// Bus addresses are IOVAs. Reserve page zero for DesignWare iMSI.
struct Pool {
    struct Block { uint32_t offset, bytes; bool used; };
    Block *blocks=nullptr;
    unsigned capacity=0, count=0;
    uint32_t bytes=0, used=0, peak=0;
    uint64_t iova=0;
    bool init(Block *metadata,unsigned slots,uint32_t length,uint64_t base){
        if(blocks || !metadata || !slots || length<8192 || length>(128u<<20) ||
           ((base|length)&4095) || base>UINT32_MAX || length>UINT64_C(0x100000000)-base)
            return false;
        blocks=metadata;capacity=slots;bytes=length;iova=base;
        count=1;used=peak=4096;blocks[0]={4096,length-4096,false};
        return true;
    }
    uint32_t allocate(size_t requested){
        if(!blocks || !requested || requested>bytes-4096)return 0;
        const uint32_t n=(uint32_t(requested)+4095u)&~4095u;
        uint32_t align=4096;
        while(align<n && align<(16u<<20))align<<=1;
        for(unsigned i=0;i<count;++i){
            const Block whole=blocks[i];
            if(whole.used)continue;
            const uint64_t bus=(iova+whole.offset+align-1)&~uint64_t(align-1);
            if(bus<iova || bus-iova>UINT32_MAX)continue;
            const uint32_t start=uint32_t(bus-iova);
            const uint32_t pad=start-whole.offset;
            if(pad>whole.bytes || n>whole.bytes-pad)continue;
            const bool tail=n<whole.bytes-pad;
            const unsigned extra=unsigned(pad!=0)+unsigned(tail);
            if(extra>capacity-count)continue;
            memmove(blocks+i+extra,blocks+i,(count-i)*sizeof(Block));
            count+=extra;
            unsigned at=i;
            if(pad)blocks[at++]={whole.offset,pad,false};
            blocks[at]={start,n,true};
            if(tail)blocks[at+1]={start+n,whole.bytes-pad-n,false};
            used+=n;if(used>peak)peak=used;
            return start;
        }
        return 0;
    }
    bool release(uint32_t offset){
        for(unsigned i=0;i<count;++i){
            if(blocks[i].offset!=offset || !blocks[i].used)continue;
            used-=blocks[i].bytes;blocks[i].used=false;
            while(i+1<count && !blocks[i+1].used){
                blocks[i].bytes+=blocks[i+1].bytes;
                memmove(blocks+i+1,blocks+i+2,(count-i-2)*sizeof(Block));--count;
            }
            if(i && !blocks[i-1].used){
                blocks[i-1].bytes+=blocks[i].bytes;
                memmove(blocks+i,blocks+i+1,(count-i-1)*sizeof(Block));--count;
            }
            return true;
        }
        return false;
    }
    uint64_t map(uint32_t offset,size_t length)const{
        if(!length || offset>=bytes || length>bytes-offset)return 0;
        for(unsigned i=0;i<count;++i){
            const Block &b=blocks[i];
            if(b.used && offset>=b.offset && offset-b.offset<b.bytes &&
               length<=b.bytes-(offset-b.offset))return iova+offset;
        }
        return 0;
    }
};
}
