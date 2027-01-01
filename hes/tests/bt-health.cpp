// Exercise the actual H4 callback sites, including the special zero-body
// branch, and the UART reset decoder in the generated Hamilton worker.
#include "HesBtHealth.h"
#include "HesHamilton.h"
#include <cassert>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>
using Bytes=std::vector<uint8_t>;
static unsigned ms=75;
static uint64_t nowMs(){return ms;}
struct BtLeAssist {};
static void btLeOnTxAcl(BtLeAssist&,const uint8_t *,unsigned){}
static void btLeResetLinks(BtLeAssist&){}
static void btLeOnRxEvent(BtLeAssist&,const uint8_t *,unsigned){}
static Bytes fifo;
static unsigned width;
static bool uartTxBytes(uintptr_t,const uint8_t *p,unsigned count){
    return count==4 && p[0]==1 && p[1]==3 && p[2]==12 && !p[3];
}
static unsigned uartRxDrain(uintptr_t,uint8_t *dst,unsigned max){
    const auto n=std::min<unsigned>(width,std::min<unsigned>(fifo.size(),max));
    if(n)std::memcpy(dst,fifo.data(),n);
    fifo.erase(fifo.begin(),fifo.begin()+n);
    return n;
}
static void IODelay(unsigned){++ms;}
#include "bt-worker.inc"
int main(){
    for(width=1;width<=72;width++){
        fifo={0xfd,4,0xff,8,4,14,4,1,3,12,0,9,4,14,4,1,1,16,0,4,14,4,1,3,12,0};
        assert(hesHciReset(0,30) && fifo.empty());
        fifo={4,0xff,7,4,14,4,1,3,12,0,4,14,4,1,3,12};
        assert(!hesHciReset(0,30));
        fifo={4,14,4,1,3,12,1};assert(!hesHciReset(0,30));
        fifo={4,16,1,3,4,14,4,1,3,12,0};assert(!hesHciReset(0,30));
    }
    for(unsigned chunk=1;chunk<=260;chunk++){
        auto &h=observedBt;h={};
        BtH4Parser a{},b{};
        BtLeAssist le{};
        auto feed=[&](bool rx,Bytes data){
            for(unsigned off=0;off<data.size();off+=chunk)
                btH4Feed(rx?b:a,le,rx,data.data()+off,std::min<unsigned>(chunk,data.size()-off));
        };
        feed(false,{1,3,12,0,2,1,2,4,0,1,3,12,0});
        feed(true,{4,14,4,1,3,12,0});
        assert(h.commands==1 && h.resets==1 && h.replies==1);
        feed(false,{1,1,4,5,0x33,0x8b,0x9e,5,0});
        feed(true,{4,15,4,0,1,1,4});
        feed(false,{1,12,32,2,1,0});
        feed(true,{4,14,4,1,12,32,12});
        feed(false,{1,66,32,6,1,1,0,0,0,0});
        h.expire(ms+1999);assert(!h.late);
        h.expire(ms+2000);h.expire(ms+3000);assert(h.late==1 && h.lastLate==0x2042);
        feed(true,{4,14,4,1,66,32,0});
        feed(false,{1,66,32,6,0,0,0,0,0,0});
        feed(true,{4,14,4,1,66,32,0});
        assert(h.classic==1 && h.extended==1 && h.legacy==1 && h.accepted==2 && h.denied==1);
        assert(h.scanOp==0x200c && h.scanStatus==12 && h.status==12 && h.failed==h.scanOp);
        Bytes br={4,47,255,1};br.resize(258);feed(true,br);
        Bytes le1={4,62,22,2,2};le1.resize(25);feed(true,le1);
        Bytes le2={4,62,26,13,1};le2.resize(29);feed(true,le2);
        le2.back()=1;feed(true,le2);
        assert(h.brReports==1 && h.leReports==3);
        assert(h.connectable==2 && !h.discoverable);
        // One connectable legacy report, then a non-connectable one.
        Bytes flags={4,62,15,2,1,0,0,0,0,0,0,0,0,3,2,1,6,0xb0};
        feed(true,flags);flags[5]=3;feed(true,flags);
        assert(h.connectable==3 && h.discoverable==1);
        flags[5]=4;feed(true,flags); // scan response
        flags[5]=0;flags[14]=3;feed(true,flags); // truncated AD
        assert(h.connectable==4 && h.discoverable==1);
        flags[4]=2;feed(true,flags); // incomplete second report
        assert(h.connectable==4 && h.discoverable==1);
        le2[2]=29;le2[5]=1;le2.back()=3;
        le2.insert(le2.end(),{2,1,2});
        feed(true,le2);
        le2[5]=9;feed(true,le2); // extended scan response
        le2[5]=0x21;feed(true,le2); // fragmented
        assert(h.connectable==5 && h.discoverable==2);
        feed(true,{4,1,1,0,4,1,1,1,4,14,4,1,2,4,0});
        assert(h.inquiryDone==1 && h.inquiryCancelled==1);
        feed(false,{1,12,32,2,1,0});h.close();h.expire(ms+4000);
        feed(true,{4,14,4,1,12,32,0});
        assert(h.accepted==2 && h.late==1);
        feed(false,{1,1,12,8,3,0,0,0,2,64,0,0});
        assert(!h.formats);
        feed(true,{4,14,4,1,1,12,0});
        assert(h.formats==15);
        feed(false,{1,1,12,8,0,0,0,0,0,0,0,0});
        feed(true,{4,14,4,1,1,12,18});
        assert(h.formats==15 && !h.pendingFormats);
        feed(false,{1,69,12,1,2,1,5,12,2,1,0});
        feed(true,{4,14,4,1,69,12,0,4,14,4,1,5,12,0});
        assert(h.mode==3 && h.filter==2);
        feed(false,{1,1,4,5,0x33,0x8b,0x9e,8,0});
        assert(h.access==1 && h.units==8);
        feed(false,{1,25,4,10,1,2,3,4,5,6,1,0,0,0});
        Bytes name={4,7,255,0};name.resize(258);feed(true,name);
        assert(h.nameRequests==1 && h.nameReplies==1);
        feed(true,{4,47,4,1,2,3,4});
        assert(h.shortEir==1);
        feed(false,{1,5,12,0,1,69,12,0,1,3,12,0});
        assert(!h.mode && !h.access && !h.formats && !h.filter);
    }
    puts("Hamilton H4 reset, unrelated events, command status, timeout and discovery counts OK");
}
