#pragma once
#include "../ufs/canoe_root.h"
namespace hesufs {
// A digest snapshot is taken under the per-window lock. The borrowed DMA
// buffers live outside that cache. Validate the whole run before delivery.
template<class Verify,class Copy>
static bool deliverRoot(const unsigned char *const *src,unsigned pages,const unsigned char *digests,
                        Verify verify,Copy copy){
    using R=RootRead;
    if(!pages || pages>R::maxPages || !src || !digests)return false;
    for(unsigned i=0;i<pages;++i){
        auto b=src[i/R::prdPages];
        if(!b || !verify(b+(i%R::prdPages)*R::page,digests+i*32))return false;
    }
    for(unsigned off=0;off<pages;off+=R::prdPages){
        auto left=pages-off;
        unsigned len=(left<R::prdPages?left:R::prdPages)*R::page;
        if(!copy(off*R::page,src[off/R::prdPages],len))return false;
    }
    return true;
}
}
