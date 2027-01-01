#include <cassert>
#include <vector>
#include <cstdio>
#include "medium_rect.h"
#include "NativeLegacyRequest.h"

int main() {
    uint32_t src[4]={0,0,1200,1920}, dst[4]={0,0,1200,1920};
    assert(hesPanelRect(dst) && dst[2]==1440 && dst[3]==2304);
    for(unsigned axis=0;axis<2;++axis) {
        unsigned next=0;
        for(unsigned i=0;i<src[2+axis];++i) {
            uint32_t r[]={0u,0u,1u,1u};
            r[axis]=i;
            assert(hesPanelRect(r) && r[axis]==next && r[axis+2]);
            next+=r[axis+2];
        }
        assert(next==dst[axis+2]);
    }
    uint32_t bad[][4]={{0,0,0,1},{0,0,1,0},{1199,0,2,1},{0,1919,1,2},
                       {1,0,UINT32_MAX,1},{0,UINT32_MAX,1,1}};
    for(auto &r:bad)assert(!hesPanelRect(r));
    std::vector<uint32_t> out(1440*2304);
    std::vector<uint8_t> lut(65536);
    for(unsigned i=0;i<256;i++)lut[i]=i;
    for(unsigned half=0;half<=1;half++) {
        const unsigned stride=half?9728:4864;
        std::vector<uint8_t> pixels(stride*1920);
        for(unsigned y=0;y<1920;y++)for(unsigned x=0;x<1200;x++) {
            uint64_t p=half?((uint64_t)(x&255)|((uint64_t)(y&255)<<16)):
                            (0xff000000u|((x&255)<<16)|((y&255)<<8));
            __builtin_memcpy(pixels.data()+stride*y+x*(4<<half),&p,4<<half);
        }
        auto blit=[&](uint64_t n){return native_legacy_blit_scaled(out.data(),out.size()*4,5760,1440,2304,
                pixels.data(),n,stride,src,dst,half,lut.data(),0xff000000u);};
        assert(!blit(stride*1919));
        assert(blit(pixels.size()));
        for(unsigned y=0;y<2304;y++)for(unsigned x=0;x<1440;x++){
            unsigned sx=(2*x+1)*5/12,sy=(2*y+1)*5/12;
            assert(out[1440*y+x]==(0xff000000u|((sx&255)<<16)|((sy&255)<<8)));
        }
    }
    puts("1200x1920 to 1440x2304: all pixels, both formats, padding, edges and short sources OK");
}
