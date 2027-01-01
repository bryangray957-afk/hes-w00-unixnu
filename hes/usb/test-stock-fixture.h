#pragma once
#include "stock243.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using S=hesusb::Stock243;
struct Board {
    uint32_t d[1024]{},q[1024]{},link[8]{},ref[24]{},gcc[38]{},aux[7]{},
             m31[128]{},eud[1]{},pcs[1024]{},combo[8]{};
    unsigned delays=0,mode=0,settles=0;
    static inline Board *active;
    static void fence(){
        auto &b=*active;
        // First sample after the PIPE uX control or UTMI mux takes
        // effect. The firmware session remains withdrawn at this point.
        const bool selected=b.board.ss?(b.d[176]&(1u<<27))!=0:(b.q[0x808/4]&0x109)==9;
        if(selected){
            if(b.mode==16)b.d[451]|=1u<<23;
            if(b.mode==17)b.d[451]^=1u<<18;
            if(b.mode==18)b.d[451]&=~(1u<<22);
            if(b.mode==19)b.d[451]|=1u<<29;
            if(b.mode==20)b.d[259]=4;
            if(b.mode==21)b.d[456]=4;
            if(b.mode==22)b.d[449]|=1u<<31;
            if(b.mode==23)b.d[523]=0x10406;
            if(b.mode==24)b.d[451]=~0u;
        }
        if(b.mode==4 && (b.d[68]&1))b.d[68]&=~1u;
        if(b.mode==5 && (b.d[68]&1))b.q[0x810/4]^=8;
        if(b.mode==6 && (b.q[0x810/4]&0x100000))b.q[0x810/4]&=~0x100000;
        if(b.mode==7 && b.d[64]==14)b.d[64]=0;
        // Simulate a controller window unavailable throughout CLK_DIS.
        if(b.mode==8)b.d[72]=(b.q[0x808/4]&256)?~0u:0x33313130;
        if(b.mode==9 || b.mode==10 || b.mode==12 || b.mode==13)b.d[451]^=4;
        if(b.mode==14)b.d[448]^=1;
    }
    static void stall(unsigned us){
        auto &b=*active;
        if(us==1500){assert(b.ref[23]&1);return;}
        if(us==25 || us==1000){
            assert(b.mode>=9 && b.settles++<8);
            assert(us==(b.settles<=4?25u:1000u));
            if(b.mode==9 || b.mode==17)b.mode=0;
            if(b.mode==11)b.d[451]|=1u<<22;
            if(b.mode==12)b.d[256]=0x3000;
            if(b.mode==13)b.d[449]|=1u<<31;
            return;
        }
        assert(us==100 && b.delays<2);
        assert(b.q[0x808/4]==(b.delays?0x4109u:0x4300u));
        if(b.mode==1)b.q[0x808/4]^=0x4000;
        if(b.mode==2)b.gcc[28]=1;
        if(b.mode==3)b.d[449]=1u<<31;
        ++b.delays;
    }
    S board;
    explicit Board(bool ss=false):board{d,q,link,ref,m31,eud,{gcc,aux,q,pcs,combo},ss,fence,stall}{
        active=this;
        gcc[1]=0xfa22f800;aux[6]=0xfa222800;
        gcc[6]=gcc[36]=gcc[37]=0x08000001;
        gcc[10]=gcc[11]=gcc[26]=gcc[27]=1;gcc[28]=ss?1:0x80000001;
        d[68]=0x102004;d[72]=0x33313130;d[80]=0x4020400a;d[83]=2;
        d[451]=0x420004;d[448]=0x80000005;d[176]=0x40001;
        d[71]=0x2060000;d[65]=0x48ad;link[4]=0x74a2ad88;
        q[0x810/4]=0x10000042;q[0x808/4]=0x4200;q[0x828/4]=0x400;
        q[0x830/4]=ss?1u<<24:0;
        ref[21]=0x12345678;ref[19]=0x20;ref[23]=0x24;
        combo[0]=1;combo[1]=!ss;combo[2]=ss;
        pcs[0xe00/4]=!ss;pcs[0xe14/4]=ss?0:64;
        pcs[0xe40/4]=ss;pcs[0xe44/4]=ss?3:0;
        m31[0x54/4]=0x6b;m31[0x3c/4]=1;m31[0x64/4]=7;m31[0xb8/4]=1;
    }
    void clean(){
        assert(!d[256] && !d[257] && !d[258] && !d[259]);
        assert(!d[450] && !d[456] && !d[515] && !d[519]);
        assert(ref[21]==0x12345678 && !eud[0]);
    }
};
