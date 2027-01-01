// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <deque>
#include <memory>
#include <vector>
#include <cstdint>

enum { NM_RES_TEXTURE_2D=2,NM_LAYOUT_UBWC_4=3 };
#include "HesReadyTexture.h"

struct Entry{
    struct {uint64_t token_id,size_bytes; void *cpu_ptr;} res;
    uint64_t allocBytes,epoch,idleSinceNs;
    unsigned kind=NM_RES_TEXTURE_2D,layout=NM_LAYOUT_UBWC_4,sampleCount=1;
    bool hsPrepared=false,hsAttempted=false;
};

int main(){
    constexpr uint64_t bytes=26u<<20;
    constexpr uint64_t born=4096;
    constexpr uint64_t start=born+HesReadyTexture::settleNs;
    void *buf=nullptr;
    assert(!posix_memalign(&buf,4096,bytes+8192));
    const std::unique_ptr<void,decltype(&free)> owner(buf,&free);
    auto *data=static_cast<uint8_t *>(buf);
    std::fill_n(data,bytes+8192,0x5a);
    const Entry e={{17,bytes,data+4096},bytes,7,born};
    assert(HesReadyTexture::eligible(e));
    for(unsigned i=0;i<13;i++){
        Entry x=e;
        switch(i){
            case 0:x.kind=1;break;
            case 1:x.layout=1;break;
            case 2:x.sampleCount=4;break;
            case 3:x.epoch=0;break;
            case 4:x.res.token_id=0;break;
            case 5:x.res.cpu_ptr=nullptr;break;
            case 6:x.allocBytes=x.res.size_bytes=4096;break;
            case 7:x.allocBytes=x.res.size_bytes=64ULL<<20;break;
            case 8:x.allocBytes-=4096;break;
            case 9:x.res.cpu_ptr=data+4097;break;
            case 10:x.hsAttempted=true;break;
            case 11:x.allocBytes=x.res.size_bytes=bytes-1;break;
            case 12:x.res.size_bytes-=4096;break;
        }
        assert(!HesReadyTexture::eligible(x));
    }
    for(unsigned mode=0;mode<7;mode++){
        std::deque<Entry> idle{e};
        HesReadyTexture h;
        Entry x{},other{};
        uint64_t ticket=0,total=bytes;
        assert(h.request() && !h.request());
        assert(!h.claim(idle,start-1,7,x,ticket));
        assert(!h.claim(idle,start,8,x,ticket));
        assert(!h.claim(idle,born+HesReadyTexture::ttlNs,7,x,ticket));
        assert(h.claim(idle,start,7,x,ticket) && ticket==1 && x.hsAttempted);
        assert(idle.empty() && h.reserved==bytes && h.count()==1);
        assert(!h.claim(idle,start,7,other,ticket));
        if(mode==0){
            h.fill(x.res.cpu_ptr,x.allocBytes);
            x.hsPrepared=true;
            assert(std::all_of(data+4096,data+4096+bytes,[](auto b){return b==0;}));
            for(unsigned j=0;j<4096;++j)assert(data[j]==0x5a && data[bytes+4096+j]==0x5a);
        }
        if(mode==2){h.purge();total=128;}
        if(mode==5)total=0;
        const bool ok=h.finish(idle,total,x,ticket,mode==3?8:7,mode==4,
                               mode==6?born+HesReadyTexture::ttlNs:start+1);
        assert(ok==(mode<=1));
        assert(!h.count() && total==(ok?bytes:(mode==2?128:0)));
        if(ok){
            assert(idle.size()==1 && idle[0].hsPrepared==(mode==0));
            assert(!h.claim(idle,start+2,7,x,ticket));
        }else assert(idle.empty());
    }
}
