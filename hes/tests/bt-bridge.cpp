// Exercise the live TX wrapper, including actual fast-interval rewriting,
// over a bounded FIFO model. Reads and writes target memory only.
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <vector>
#include "HesBtBridge.h"
#include "HesBtRecovery.h"
#include "HesBtHealth.h"
static hes::BtHealth observedBt{};
static int hes_bt_epoch_active(unsigned){return 1;}
static void read_random(void *,unsigned){assert(false);}
struct BtLeAssist {
    bool fastInterval;
    unsigned fastRewrites,logged,txH4;
    hes::BtBatch txFramer;
};
struct BtCtx {
    struct {uintptr_t va;} se;
    unsigned activeBaud;
    uint8_t bdaddr[6];
    BtLeAssist le;
};
static void iceland_power_log(const char *,...){}
using Bytes=std::vector<uint8_t>;
static Bytes wire,prior,observed;
static unsigned oldCalls;
static bool uartTxBytes(uintptr_t,const uint8_t *p,unsigned n,void *){
    prior.insert(prior.end(),p,p+n);++oldCalls;return true;
}
#include "bt-rewrite.inc"
#include "bt-previous.inc"
static void btH4Feed(unsigned &,BtLeAssist &,bool isRx,const uint8_t *p,unsigned n){
    assert(!isRx);observed.insert(observed.end(),p,p+n);
}
enum Reg {kGeniRxFifoSt=0x804,kGeniTxFifoSt=0x800,kGeniMIrqSt=0x610,kGeniMIrqClr=0x618,
          kGeniMCmd0=0x600,kUartTxTransLen=0x270,kGeniTxFifo=0x700};
enum Fault {None,Stuck,DoneMissing,Reject,Partial,Defer};
static struct {
    Fault mode;
    unsigned calls,remaining,rx,available,spaceChecks,us,sleeps;
    unsigned cancel,abort;
    bool active;
} hw;
static unsigned native_bt_stats[16];
static uint64_t nowMs(){return hw.us/1000;}
static void IODelay(unsigned n){hw.us+=n;assert(hw.us<=400000);}
static void IOSleep(unsigned n){++hw.sleeps;IODelay(1000*n);}
static void uartRxDrainToRing(BtCtx *){++hw.rx;}
static uint32_t rd32(uintptr_t,unsigned off){
    if(off==0x40)return 4096u+hw.active;
    if(off==kGeniRxFifoSt)return 1;
    if(off==kGeniMIrqSt){
        if(hw.mode==Partial && hw.spaceChecks)return 1;
        if(hw.remaining || hw.mode==DoneMissing)return 0;
        return hw.mode==Reject?9:1;
    }
    assert(off==kGeniTxFifoSt);
    if(hw.mode==Stuck || (hw.mode==Defer && hw.us<3000))return 14;
    hw.available=14-(hw.spaceChecks++%14);
    return 14-hw.available;
}
static void wr32(uintptr_t,unsigned off,uint32_t v){
    if(off==0x604){
        assert(hw.active);
        if(v==4){++hw.cancel;if(hw.mode!=DoneMissing)hw.active=false;}
        else{assert(v==2 && hw.cancel==1);++hw.abort;hw.active=false;}
        return;
    }
    if(off==kGeniMIrqClr)return;
    if(off==kGeniMCmd0){++hw.calls;assert(v==(1u<<27));hw.active=hw.mode==Stuck || hw.mode==DoneMissing;return;}
    if(off==kUartTxTransLen){hw.remaining=v;return;}
    assert(off==kGeniTxFifo && hw.available && hw.remaining);
    --hw.available;--hw.remaining;wire.push_back(uint8_t(v));
}
#include "HesBtUart.inc"
#include "HesBtLive.inc"
static void reset(Fault mode=None){
    hw={};hw.mode=mode;wire.clear();prior.clear();observed.clear();oldCalls=0;
    memset(native_bt_stats,0,sizeof native_bt_stats);
}
int main(){
    // ACL/ISO bodies contain apparent commands and IBS bytes. Never parse them.
    Bytes cmd={1,0x13,0x20,14,1,0,12,0,24,0,4,0,100,0,0,0,0,0};
    Bytes data={0xfd,1,3,12,0,2,1,2,18,0};
    data.insert(data.end(),cmd.begin(),cmd.end());
    data.insert(data.end(),{5,1,0,5,0x80,1,3,12,0,0xfd,3,1,2,2,1,0xfc});
    data.insert(data.end(),cmd.begin(),cmd.end());
    data.insert(data.end(),{1,0,0xfc,255});
    for(unsigned i=0;i<255;++i)data.push_back(uint8_t(i));
    while(data.size()<1024)data.push_back(0);
    for(unsigned step=1;step<=1024;++step){
        reset();
        Previous old{};
        BtCtx b{};b.activeBaud=3200000;
        b.le.fastInterval=old.le.fastInterval=true;
        unsigned sent=0,all=0;
        for(unsigned off=0;off<data.size();off+=step){
            const unsigned n=std::min<unsigned>(step,data.size()-off);
            previous(&old,data.data()+off,n);
            assert(btTxSendFramed(&b,data.data()+off,n,7,sent));
            all+=sent;
        }
        assert(b.le.fastRewrites==1 && old.le.fastRewrites==1);
        assert(all==data.size() && wire==prior && observed==wire);
        assert(hw.calls<=(1024+step-1)/step && hw.rx && native_bt_stats[6]==all);
    }
    reset();
    BtCtx b{};b.le.fastInterval=true;b.activeBaud=3200000;
    unsigned sent=123;assert(btTxResume(&b,sent) && !sent);
    assert(btTxSendFramed(&b,cmd.data(),10,13,sent) && sent==0);
    assert(btTxSendFramed(&b,cmd.data(),cmd.size(),14,sent) && sent==cmd.size());
    assert(wire.size()==cmd.size() && b.le.fastRewrites==1);
    Bytes tail(258,0);tail[0]=1;tail[3]=255;
    assert(btTxSendFramed(&b,tail.data(),tail.size(),14,sent) && !sent);
    Bytes fill(1024,0);
    assert(btTxSendFramed(&b,fill.data(),fill.size(),14,sent) && sent==1282);
    assert(!btTxSendFramed(&b,fill.data(),1025,14,sent));
    for(auto f:{Stuck,DoneMissing,Reject,Partial,Defer}){
        reset(f);
        b.le.fastInterval=false;
        bool ok=btTxSendFramed(&b,data.data(),data.size(),42,sent);
        assert(ok==(f==Defer) && hw.calls==1 && hw.rx);
        if(!ok)assert(!sent && !native_bt_stats[6] && native_bt_stats[12] && observed.empty());
        if(f==Stuck || f==DoneMissing)assert(hw.sleeps>100 && hw.us<206000 &&
            hw.cancel==1 && hw.abort==unsigned(f==DoneMissing) && !hw.active);
        if(f==Defer)assert(hw.sleeps && wire==data && observed==wire && sent==data.size());
    }
    reset();hw.active=true;
    assert(!uartTxBytes(0,data.data(),data.size()) && !hw.calls && !hw.cancel && native_bt_stats[12]==5);
    for(unsigned x=0;x<16;++x){
        auto ms=hes::btIdleMs(x&1,x&2,x&4,x&8);
        assert(ms>=1 && ms<=1000);
        if(x&2)assert(ms<=50);
        if(!(x&1))assert(ms<=10);
    }
    reset();
    Bytes acl(1024,1);acl[0]=2;acl[3]=251;acl[4]=3;
    Previous old{};
    old.le.fastInterval=b.le.fastInterval=true;
    previous(&old,acl.data(),acl.size());
    assert(btTxSendFramed(&b,acl.data(),acl.size(),55,sent));
    assert(prior==wire && wire==acl && oldCalls==3 && hw.calls==1);
    printf("HES Hamilton H4, 1024 chunk sizes, ACL sends %u to %u, %u FIFO space polls, reconnect and CTS faults OK\n",
           oldCalls,hw.calls,hw.spaceChecks);
}
