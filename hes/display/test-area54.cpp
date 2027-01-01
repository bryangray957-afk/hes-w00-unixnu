#include <cassert>
#include <vector>
#include <cstdio>
#include "NativeLegacyRequest.h"
#include "area54.h"
#define HES_AREA54 1
#include "medium_rect.h"
int main(){
    uint32_t from[]={0u,0u,1800u,2880u},to[]={0u,0u,1800u,2880u};
    assert(hesPanelRect(to) && to[2]==1440 && to[3]==2304);
    for(unsigned y=0;y<2880;y++){
        uint32_t r[]={y%1800,y,1u,1u};
        assert(hesPanelRect(r) && native_legacy_rect_in_bounds(r,1440,2304));
    }
    uint32_t bad[]={0u,1u,1800u,UINT32_MAX};
    assert(!hesPanelRect(bad));
    std::vector<uint32_t> out(1440*2304);
    std::vector<uint8_t> lut(65536);
    for(unsigned i=0;i<256;i++)lut[i]=i;
    for(unsigned half=0;half<=1;half++){
        const unsigned stride=half?14592:7296;
        std::vector<uint8_t> data(stride*2880);
        auto color=[](unsigned x,unsigned y){return ((x*149+y*13)&255)<<16|((y*77+x*33)&255)<<8|((x^y)&255);};
        for(unsigned y=0;y<2880;y++)for(unsigned x=0;x<1800;x++){
            unsigned c=color(x,y);
            uint64_t p=half?uint64_t(c>>16)|(uint64_t(c&0xff00)<<8)|(uint64_t(c&255)<<32):c;
            __builtin_memcpy(data.data()+y*stride+x*(4<<half),&p,4<<half);
        }
        auto run=[&](unsigned n,unsigned size){return hesArea54(out.data(),size,5760,1440,2304,
            data.data(),n,stride,from,to,half,lut.data(),0xff000000u);};
        assert(!run(stride*2879,out.size()*4) && !run(data.size(),out.size()*4-4));
        assert(run(data.size(),out.size()*4));
        for(unsigned y=0;y<2304;y++)for(unsigned x=0;x<1440;x++){
            unsigned rgb[3]={};
            for(unsigned j=0;j<5;j++)for(unsigned i=0;i<5;i++){
                unsigned c=color((5*x+i)/4,(5*y+j)/4);
                for(int k=0;k<3;k++)rgb[k]+=(c>>(8*k))&255;
            }
            unsigned want=0xff000000;
            for(int k=0;k<3;k++)want|=((rgb[k]+12)/25)<<(8*k);
            assert(out[y*1440+x]==want);
        }
    }
    puts("5:4 area filter verified against 25 subpixel samples per pixel in BGRA and RGhA");
}
