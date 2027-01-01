#include <cassert>
#include <cstdio>
#include <vector>
#include "HesRates.h"
#include "hd224.h"
struct Bus {
    unsigned reg[256]={}, time=0xffff0000u,step=320000,active=0,packets=0,ms=0;
    bool allow=true,offline=false,timeout=false,wrong=false,stuck=false;
    std::vector<unsigned> buf;
    Bus(){reg[1]=0x1f5;reg[0x3c/4]=0x14000000;reg[0x84/4]=4;reg[0x4c/4]=12;}
    bool open(){return !offline;}
    bool owned(){return allow;}
    void record(const char*,unsigned,unsigned,unsigned){}
    unsigned stamp(){return time;}
    void sleepMs(){if(++ms%10==0)time+=step;}
    void delayUs(unsigned){}
    unsigned read(unsigned off){return reg[off/4];}
    void write(unsigned off,unsigned value){
        ++active;
        if(off==0x17c){buf.push_back(value);return;}
        if(off==0x110){assert(value==1);reg[off/4]=0;return;}
        if(off==0x90){
            assert(value==1 && reg[0x15c/4]==0x30006);
            unsigned n=reg[0x4c/4]/4;
            assert(n==(packets?13u:15u) && buf.size()==n+1 && buf[n]==0);
            for(unsigned i=0;i<n;i++){
                assert(buf[i]==(packets?hd60[i]:hd120[i]));
                assert((buf[i]>>16)==(i+1==n?0x8015u:0x15u));
            }
            packets++;buf.clear();
            if(!timeout)reg[0x110/4]=1;
            if(stuck)reg[2]=1;
            step=packets==2?320000:wrong?200000:160000;
            return;
        }
        assert(off==0x4c || off==0x15c || off==0x1ec);
        reg[off/4]=value;
    }
};
int main(){
    Bus good;
    assert(hd224::select(good)==120 && good.packets==1 && good.read(0x4c)==12 && good.read(0x15c)==0);
    Bus fast;fast.step=160000;assert(hd224::select(fast)==120 && !fast.active);
    for(unsigned i=0;i<12;i++){
        Bus b;
        switch(i){
            case 0:b.offline=true;break;
            case 1:b.step=0;break;
            case 2:b.step=213333;break;
            case 3:b.reg[1]=0x1f7;break;
            case 4:b.reg[2]=2;break;
            case 5:b.reg[0x110/4]=1;break;
            case 6:b.reg[0x3c/4]=0;break;
            case 7:b.reg[0x84/4]=0;break;
            case 8:b.reg[0x15c/4]=6;break;
            case 9:b.reg[0x1ec/4]=1;break;
            case 10:b.reg[0x390/4]=2;break;
            case 11:b.allow=false;break;
        }
        assert(hd224::select(b)==60 && !b.active);
    }
    Bus slow;slow.timeout=true;assert(hd224::select(slow)==60 && slow.packets==1);
    Bus wrong;wrong.wrong=true;assert(hd224::select(wrong)==60 && wrong.packets==2 && wrong.step==320000);
    Bus busy;busy.stuck=true;assert(hd224::select(busy)==60 && busy.read(0x15c)==0x30006);
    puts("HD224 120 Hz: packets, TE wrap, fallback, busy/timeout, 12 no-write guards OK");
}
