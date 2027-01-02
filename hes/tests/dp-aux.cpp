// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../usb/HesWcdAux.h"
#include "../usb/HesWcdSwitch.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
using namespace hesusb;
struct Codec {
    unsigned count=0,fail=0,writes=0;
    uint8_t page=3;
    uint8_t data[0x500]{};
    bool stale=false,reached=false,blocked=false,waking=false,trace=false,hosting=false;
    int actual=-1;
    Codec(){
        data[0x403]=0xf8;data[0x404]=0x14;data[0x415]=0x80;
        data[0x419]=0x11;data[0x081]=0x26;
        data[0x002]=data[0x02c]=0x22;data[0x025]=data[0x029]=1;
    }
    bool fault(){if(++count==fail)blocked=true;return blocked;}
    void pause(unsigned us){
        assert(us==35 || us==40 || us==10000);
        if(us==10000){
            waking=false;
            if(trace)printf("sleep %u\n",us);
        }
    }
    bool get(uint8_t off,uint8_t &v){
        assert(!waking);
        if(fault())return false;
        if(!off)v=page;
        else if(page==4 && off==7){
            v=actual>=0?actual:stale?0:((data[0x404]&0xc0)==0x40?0x48:0x84);
        }else v=data[page*256+off];
        return true;
    }
    bool put(uint8_t off,uint8_t v){
        assert(!waking);
        if(blocked)return false;
        const bool lost=fault();
        if(lost && !reached)return false;
        ++writes;
        if(!off){assert(v<=4);page=v;}
        else{
            unsigned reg=page*256+off,bits=0;
            switch(reg){
            case 2:case 0x2c:bits=32;break;
            case 0x25:case 0x29:case 0x1f:case 0x22:bits=1;break;
            case 0x419:bits=0x10;break;
            case 0x80:bits=0xe0;break;
            case 0x81:bits=7;break;
            case 0x403:bits=hosting?0x18:0x60;break;
            case 0x415:assert(hosting);bits=0x80;break;
            case 0x404:bits=0xc0;assert(!(data[0x403]&0x60));break;
            default:assert(false);
            }
            assert(!((data[reg]^v)&~bits));
            if(reg==0x419 && !(v&0x10))waking=true;
            if(trace)printf("set %u %u %u\n",reg,bits,v&bits);
            data[reg]=v;
        }
        return !lost;
    }
};
static unsigned run(bool rev,unsigned failure=0,bool reached=false){
    WcdAux aux;Codec w;
    const auto before=w;
    w.fail=failure;w.reached=reached;
    bool ok=aux.apply(w,true,rev);
    if(ok){
        assert(w.page==3 && (w.data[0x403]&0x78)==0x78);
        assert(w.data[0x404]==(rev?0x94:0x54) && w.data[0x415]==0x80);
        assert((w.data[0x81]&7)==1 && aux.count==12);
        assert(!aux.apply(w,true,!rev));
        ok=aux.apply(w,false,false);
    }
    assert(ok==!failure);
    w.blocked=false;
    assert(aux.apply(w,false,false));
    assert(!aux.pending() && before.page==w.page && !memcmp(before.data,w.data,sizeof w.data));
    return w.count;
}
// A dock uses both paths. Restore only AUX first, without putting the
// still-owned D+/D- switch back into standby. Repeat for lost ACK before
// and after each write, including a page select on the undo path.
static unsigned dock(bool reverse,unsigned fail=0,bool reached=false){
    Codec w;
    WcdSwitch host;
    WcdAux aux;
    w.hosting=true;
    w.data[0x403]=0x80;w.data[0x415]=0;
    const Codec initial=w;
    assert(host.apply(w,true) && host.pending());
    assert(w.data[0x403]==0x98 && w.data[0x415]==0x80 && (w.data[0x419]&0x10)==0);
    const Codec usb=w;
    w.hosting=false;w.count=0;w.fail=fail;w.reached=reached;
    bool ok=aux.apply(w,true,reverse);
    if(ok){
        assert(w.data[0x403]==0xf8 && w.data[0x404]==(reverse?0x94:0x54));
        ok=aux.apply(w,false,false);
    }
    const unsigned transactions=w.count;
    assert(ok==!fail);
    w.blocked=false;
    assert(aux.apply(w,false,false) && !aux.pending());
    assert(w.page==usb.page && !memcmp(usb.data,w.data,sizeof w.data));
    w.hosting=true;
    assert(host.apply(w,false) && !host.pending());
    assert(w.page==initial.page && !memcmp(initial.data,w.data,sizeof w.data));
    return transactions;
}
int main(int argc,char **argv){
    if(argc==2 && !strcmp(argv[1],"--stock")){
        for(bool reverse:{false,true}){
            Codec sample;WcdAux mux;sample.trace=true;
            assert(mux.apply(sample,true,reverse));
            for(unsigned v=0;v<=255;v++){
                Codec w;WcdAux aux;w.actual=v;
                const bool good=aux.apply(w,true,reverse);
                if(good)printf("MG %u %u\n",unsigned(reverse),v);
                assert(aux.apply(w,false,false) && !aux.pending());
            }
        }
        return 0;
    }
    assert(argc==1);
    unsigned tests=0;
    for(bool reverse:{false,true}){
        Codec all;WcdAux mux;
        const unsigned steps=dock(reverse);
        for(unsigned i=1;i<=steps;i++)for(bool reached:{false,true})dock(reverse,i,reached);
        all.data[0x080]=0x1f;
        assert(mux.apply(all,true,reverse) && all.data[0x080]==0xff);
        assert(mux.apply(all,false,reverse) && all.data[0x080]==0x1f);
        unsigned n=run(reverse);
        for(unsigned i=1;i<=n;i++)for(bool pushed:{false,true}){
            run(reverse,i,pushed);tests++;
        }
    }
    for(unsigned reason=0;reason<6;reason++){
        Codec w;WcdAux aux;
        if(!reason)w.stale=true;
        if(reason==1)w.data[0x403]&=~0x80;
        if(reason==2)w.data[0x404]=0x28;
        if(reason==3)w.data[0x403]|=3;
        if(reason==4)w.data[0x403]&=~8;
        if(reason==5)w.data[0x403]&=~16;
        const auto before=w;
        assert(!aux.apply(w,true,false) && !aux.pending() && before.page==w.page &&
               !memcmp(before.data,w.data,sizeof w.data));
        assert(aux.reason==(reason==0?9:reason==1?6:reason==3?7:8));
        assert(aux.faultReg==(reason==0?0x407:reason==1 || reason==3?0x403:0x404));
        if(reason)assert(w.writes==2); // select, restore, no register writes
    }
    printf("HES WCD939x SBU polarity, USB2 coexistence, MG readback and %u disconnect points OK\n",tests);
}
