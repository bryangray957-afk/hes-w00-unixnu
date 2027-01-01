// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include "HesHamilton.h"
#include "HesBtRecovery.h"
#include "HesBtHealth.h"
struct BtCtx {
    struct {uintptr_t va;} se;
    struct {bool enabled,fastInterval; unsigned partial;} le;
    bool fwLoaded,uartReady,rtsPaused,engine,irqAttached;
    unsigned activeBaud,rxHead,rxLen,rxSynthRem;
    int powerReq;
};
using wait_result_t=int;
static BtCtx ctx,*hesFront=&ctx;
static hes::BtHealth observedBt;
static unsigned native_bt_stats[16],hes_bt_recovery[6];
static unsigned clockMs,versionAttempts,fc48,respond,resetCalls,active,txAbort,rxAbort;
static unsigned lastStatus,acks,waits,attaches,connections,trial;
static bool releaseTx,stuck,mismatch;
static std::vector<unsigned> stages;
constexpr unsigned kGeniManualRfr=1,kGeniTxCfg=2,kGeniSeIrqEn=3,kGeniMIrqClr=4,kGeniSIrqClr=5,kQcaBaud3200000=17;
static void wr32(uintptr_t,unsigned off,unsigned val){
    if((off==0x604 || off==0x634) && val==4)return;
    if(off==0x604){assert(val==2);++txAbort;if(!stuck)active&=~1u;}
    if(off==0x634){assert(val==2);++rxAbort;if(!stuck)active&=~4096u;}
}
static unsigned rd32(uintptr_t,unsigned off){assert(off==0x40);return active;}
static void IOSleep(unsigned ms){clockMs+=ms;}
static void IODelay(unsigned){++clockMs;}
static uint64_t nowMs(){return clockMs;}
static bool seSetBaud(BtCtx *b,unsigned baud){b->activeBaud=baud;return true;}
static unsigned uartRxDiscardMs(uintptr_t,unsigned){return 0;}
static bool uartTxBytes(uintptr_t,const uint8_t *p,unsigned n){
    if(n==5 && p[1]==0x48){++fc48;return true;}
    if(n==5 && p[4]==0x19){assert(ctx.activeBaud==3200000u);++versionAttempts;return true;}
    return false;
}
static unsigned uartRxDrain(uintptr_t,uint8_t *p,unsigned n){
    if(!respond || versionAttempts!=respond)return 0;
    uint8_t ack[]={4,14,5,1,0,252,0,25};
    assert(n>=sizeof ack);memcpy(p,ack,sizeof ack);return sizeof ack;
}
#include "HesHamilton.inc"
static int reset(bool high){assert(!high);++resetCalls;return 0;}
static int (*iceland_wcn_bt_reset)(bool)=reset;
struct Stop{};
static int current_thread(){return 0;}
static void thread_terminate(int){throw Stop{};}
static void btFailed(unsigned stage){lastStatus=stage;}
static unsigned negotiated=3200000;
static void qbt_transport_boot_result(int error,const char*,unsigned speed){
    assert(!error && speed==negotiated && hes_bt_recovery[0]==hes::Online);
    ++acks;
}
static void btWaitMs(BtCtx *b,unsigned){
    assert(lastStatus && (hes_bt_recovery[0]==hes::Offline));
    assert(!b->rxLen && !b->le.partial && !observedBt.address.deferred);
    ++waits;
    if(!releaseTx || waits>2)throw Stop{};
    b->powerReq=1;
    if(waits==1)stuck=false;
}
static unsigned btBringUp(BtCtx *b,unsigned mode,bool cold){
    assert(cold==(!trial) && mode==2 && trial<stages.size());
    assert(!active && !b->fwLoaded && !b->engine && !observedBt.address.pending);
    unsigned stage=stages[trial++];
    if(mismatch)native_bt_stats[15]=7;
    if(stage)return stage;
    if(!b->irqAttached){b->irqAttached=true;++attaches;}
    b->activeBaud=negotiated;
    b->fwLoaded=b->uartReady=b->engine=true;
    return 0;
}
static unsigned btServe(BtCtx *b){
    if(++connections==stages.size() || trial==stages.size())throw Stop{};
    active=4097;b->rxLen=9;b->le.partial=4;observedBt.address.pending=observedBt.address.deferred=true;
    return 10;
}
#include "HesBtRecovery.inc"
static void run(std::vector<unsigned> plan,bool reopen=false,bool stall=false,bool bad=false){
    ctx={};ctx.le.enabled=true;
    observedBt={};
    memset(hes_bt_recovery,0,sizeof hes_bt_recovery);
    resetCalls=attaches=trial=connections=lastStatus=active=txAbort=rxAbort=acks=waits=0;
    stages=plan;releaseTx=reopen;stuck=stall;mismatch=bad;
    try{btWorker(reinterpret_cast<void*>(2),0);}catch(Stop&){}
    assert(trial==plan.size() && ctx.le.enabled);
}
int main(){
    assert(!hesHciReset(0,10));
    for(unsigned reply:{0u,1u,2u}){
        fc48=versionAttempts=0;respond=reply;
        assert(switchBaud3200000(&ctx)==bool(reply));
        assert(fc48==1 && versionAttempts==(reply==1?1:2));
    }
    for(unsigned fail:{3u,4u,5u,6u,7u,9u}){
        run({fail,0});assert(acks==1 && !waits && hes_bt_recovery[3]==1);
    }
    run({4,4,4});assert(!acks && lastStatus==4 && waits==1);
    run({4,4,4,0},true);assert(acks==1 && waits==1);
    run({0,0},true);
    assert(acks==2 && attaches==1 && waits==1 && txAbort==1 && rxAbort==1 && resetCalls==1);
    assert(hes_bt_recovery[5]==1 && observedBt.address.aborted==1);
    run({0,0},true,true);assert(acks==2 && attaches==1 && waits==1 && txAbort==2);
    run({7},true,false,true);assert(!acks && !waits && hes_bt_recovery[0]==hes::Blocked);
    negotiated=115200;
    run({9,0});assert(acks==1 && ctx.activeBaud==115200);
    puts("Hamilton delayed baud reply, bounded startup retries, serial abort, fresh open and identity lock OK");
}
