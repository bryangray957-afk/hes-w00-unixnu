// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "HesTilePlan.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <random>
int main(){
    uint32_t checked=0, pairs=0, singles=0;
    auto check=[&](uint32_t w,uint32_t h,uint32_t aw,uint32_t ah,uint32_t pixels,bool wide){
        const auto W=((w+aw-1)/aw)*aw,H=((h+ah-1)/ah)*ah;
        uint32_t bw=0,bh=0,tiles=UINT32_MAX,aspect=UINT32_MAX,bestTx=UINT32_MAX;
        for(uint32_t x=aw;x<=W;x+=aw){
            const uint32_t y=std::min(H,pixels/x)/ah*ah;
            if(y<ah)continue;
            const uint32_t tx=(w+x-1)/x,ty=(h+y-1)/y,n=tx*ty;
            const auto a=x>y?x-y:y-x;
            if(n<tiles || (n==tiles && (wide?tx<bestTx:a<aspect))){
                bw=x;bh=y;tiles=n;aspect=a;bestTx=tx;
            }
        }
        uint32_t x=0,y=0,k=0;
        const bool fast=hesSmallGrid(w,h,W,H,aw,ah,pixels,wide,x,y,k);
        if(fast)assert(k==tiles && x==bw && y==bh);
        if(W<=16416 && H<=16384)assert(fast==(tiles<=2));
        singles+=fast && k==1;
        pairs+=fast && k==2;
        ++checked;
    };
    for(bool wide:{true,false})for(auto aw:{96u,192u}){
        for(unsigned w=aw;w<=3072;w+=aw)for(unsigned h=32;h<=3072;h+=32){
            for(unsigned cap:{w*h,(w*h)/2,w*h-1,(w*h)/2-1,2070528u,4141056u})
                check(w-aw/2,h-15,aw,32,cap,wide);
        }
        for(auto w:{1440u,2304u,2560u,2880u})for(auto h:{1440u,2304u,2560u,2880u})
            for(unsigned cpp:{1u,2u,4u,8u,16u})check(w,h,aw,32,0xfcc000/cpp,wide);
    }
    std::mt19937 rnd(0x840);
    for(unsigned i=0;i<300000;++i){
        const auto w=1+rnd()%16384,h=1+rnd()%16384,pixels=rnd()%(w*h*2+1);
        check(w,h,(rnd()&1)?96:192,32,pixels,(rnd()&1));
    }
    std::printf("%u matched plans, %u single, %u pair, rest original\n",checked,singles,pairs);
}
