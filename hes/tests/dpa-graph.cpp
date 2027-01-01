// SPDX-License-Identifier: BSD-2-Clause-Patent
// Use the actual HES session and AudioReach packets with an in-memory ADSP.
#include <cassert>
#include <cstdio>
#include <deque>
#include "HesDpaPcm.h"
#include "HesMicQueue.h"
#include "HesPlayback.h"
#include "period-constants.inc"
constexpr uint64_t kLowDmaPa=0xafd00000ull;
#define HES_MIC_INPUT 1

struct AudioCtx {
    uint32_t token=0,adspUp=1,inFlight=0,memHandle=0;
    bool running=false;
    uint8_t *dmaVa=nullptr;
    uint64_t dspAddr=0;
    hes::pcm::Output<kSlots> playback{};
};
using IOLock=bool;
static IOLock gate;
static void IOLockLock(IOLock *lock){assert(!*lock);*lock=true;}
static void IOLockUnlock(IOLock *lock){assert(*lock);*lock=false;}
static uint64_t tick;
static int native_audio_stats[16];
static unsigned calls,fail_at,stop_at,drop_at,requests,writes,finished,wrong,unmapped,closed;
static AudioCtx *inputRx,*dpaRx;
static std::deque<ArAnswer> answers;
static uint64_t nowMs(){return tick;}
static void IOSleep(uint32_t ms){tick+=ms;}
static void wakeAudio(AudioCtx *){}
static unsigned audioSeen(AudioCtx *){return 0;}
static void waitPlayback(AudioCtx *,unsigned,unsigned ms){tick+=ms;}
static void cacheClean(const void *,unsigned bytes){assert(bytes==hes::dpa::bytes);}
static void hes_record(const char *s){assert(!strncmp(s,"MARK DAILY DPA",14));}
static bool nextAnswer(AudioCtx *,ArAnswer &ans,unsigned timeout){
    if(answers.empty()){tick+=timeout;return false;}
    ++tick;ans=answers.front();answers.pop_front();return true;
}
static bool gprSend(AudioCtx *,const uint8_t *,uint32_t);
#include "HesAudioReply.inc"
#include "dpa-session.inc"
#include "HesDpaExports.inc"

static uint32_t word(const uint8_t *p){uint32_t v;memcpy(&v,p,sizeof v);return v;}
static uint16_t half(const uint8_t *p){uint16_t v;memcpy(&v,p,sizeof v);return v;}
static void reply(const GprPacket &in,uint32_t op,uint32_t x=0,uint32_t y=0,uint32_t z=0){
    GprPacket ack{};
    ack.src_domain=in.dst_domain;ack.dst_domain=in.src_domain;
    ack.src_port=in.dst_port;ack.dst_port=in.src_port;
    ack.token=in.token;ack.opcode=op;
    uint32_t fields[]={x,y,z,0};
    uint8_t data[GPR_MAX_PACKET];
    auto n=gpr_encode(data,sizeof data,&ack,fields,op==AR_OP_WRITE_DONE?16:op==GPR_OP_BASIC_RESULT?8:4);
    ArAnswer ans{};
    assert(n && ar_parse(data,n,&ans)>0 && ans.dst_port==HesDpaPort && !hes::mic::isCapture(ans));
    answers.push_back(ans);
}
static unsigned cfg;
static bool gprSend(AudioCtx *a,const uint8_t *data,uint32_t len){
    assert(!gate && a==dpaRx);
    GprPacket g{};
    assert(gpr_decode(data,len,&g)==GprOk && g.src_port==HesDpaPort && g.token);
    const auto p=g.payload;
    if(g.opcode==AR_OP_WRITE){
        assert(g.dst_port==HesDpaShmem && g.payload_bytes==44);
        uint64_t addr=word(p)|(uint64_t(word(p+4))<<32);
        assert(addr==a->dspAddr+(g.token%hes::dpa::slots)*hes::dpa::bytes);
        assert(addr>=a->dspAddr && (addr-a->dspAddr)+word(p+12)<=hes::dpa::window);
        assert(word(p+8)==a->memHandle && word(p+12)==hes::dpa::bytes);
        ++writes;
        if(writes==finished){hes_dpa_offer(0);return true;}
        if(finished)reply(g,AR_OP_WRITE_DONE,word(p),word(p+4),wrong?99:word(p+8));
        return true;
    }
    ++calls;
    if(g.opcode==AR_OP_MEM_MAP)++requests;
    if(calls==drop_at)return true;
    if(calls==stop_at)hes_dpa_offer(0);
    if(calls==fail_at){reply(g,GPR_OP_BASIC_RESULT,g.opcode,17);return true;}
    switch(g.opcode){
    case AR_OP_MEM_MAP:
        assert(word(p+8)==0xafd08000 && word(p+16)==hes::dpa::window);
        reply(g,AR_OP_MEM_MAP_DONE,0x9f);return true;
    case AR_OP_MEM_UNMAP:
        assert(word(p)==0x9f);++unmapped;break;
    case AR_OP_GRAPH_CLOSE:++closed;break;
    case AR_OP_SET_CFG:
        if(g.dst_port==HesDpaShmem)break;
        assert(g.dst_port==AR_APM_IID && g.payload_bytes>=32);
        for(unsigned at=16;at<g.payload_bytes;){
            auto *b=p+at;
            assert(g.payload_bytes-at>=16);
            unsigned iid=word(b),id=word(b+4),size=word(b+8);
            assert(!word(b+12) && size<=g.payload_bytes-at-16);
            b+=16;
            if(iid==HesDpaSink){
                if(id==0x08001017){
                    assert(word(b)==48000 && half(b+4)==24 && half(b+6)==2 && word(b+8)==1);
                    cfg|=1;
                }else if(id==0x08001018){assert(word(b)==1);cfg|=2;}
                else{assert(id==0x08001154 && !word(b) && !word(b+4) && !word(b+8));cfg|=4;}
            }else{
                assert(id==0x08001008 && size>=30 && (iid==HesDpaDec || iid==HesDpaCnv));
                bool hw=iid==HesDpaCnv;
                assert(half(b+12)==(hw?24:16) && half(b+16)==(hw?32:16) &&
                       half(b+18)==(hw?23:15) && half(b+26)==2 && b[28]==1 && b[29]==2);
                cfg|=hw?8:16;
            }
            at+=16+size;
        }
        break;
    case AR_OP_GRAPH_OPEN:case AR_OP_GRAPH_PREPARE:case AR_OP_GRAPH_START:case AR_OP_GRAPH_STOP:break;
    default:assert(false);
    }
    reply(g,GPR_OP_BASIC_RESULT,g.opcode,0);
    return true;
}
static DpaOutput d;
static HesDpaRing user,other;
alignas(16384) static uint8_t area[65536];
static void reset(){
    calls=fail_at=stop_at=drop_at=requests=writes=finished=wrong=unmapped=closed=cfg=0;
    answers.clear();gate=false;d={};user={};other={};
    memset(area,0x5a,sizeof area);
    d.rx.dmaVa=area+32768;dpaRx=&d.rx;d.gate=&gate;dpaDevice=&d;
    hes_dpa_offer(0);
    assert(hes_dpa_client(&user,0) && !hes_dpa_client(&other,0));
    assert(!hes_dpa_client(&user,2));
    hes_dpa_offer(42);
    assert(user.attached==42 && hes_dpa_client(&user,2) && !hes_dpa_client(&other,2));
    assert(!hes_dpa_wanted(42));
    user.produced=480*4;
    assert(hes_dpa_wanted(42) && !hes_dpa_wanted(41));
    hes_dpa_engine(42);
}
static void finish(){
    for(unsigned i=0;i<32768;++i)assert(area[i]==0x5a);
    assert(hes_dpa_client(&user,3) && !d.user && !dpaCurrent(&d));
}
int main(){
    for(unsigned i=0;i<5;++i){
        reset();
        DpaSession s{d,d.rx,dpaCurrent(&d)};
        if(i==1)fail_at=1;
        int opened=s.open();
        if(opened || cfg!=31 || requests!=(i==1?2u:1u))
            fprintf(stderr,"DPA open i %u status %d mask %u maps %u calls %u dsp %u\n",i,opened,cfg,requests,calls,s.status);
        assert(!opened && cfg==31 && requests==(i==1?2u:1u));
        if(i==2)user.produced=HesDpaFrames+1;
        if(i==3)wrong=1;
        if(i!=4)finished=84;
        int rc=s.pump();
        if(i<2)assert(s.periods==80 && rc==0 && !hes_dpa_wanted(42));
        if(i==2)assert(rc==-9 && !writes);
        if(i==3)assert(rc==-11 && !s.periods);
        if(i==4)assert(rc==-10 && !s.periods);
        assert(s.close() && unmapped==1 && closed==1);
        finish();
    }
    for(unsigned i=1;i<=8;i++){
        reset();stop_at=i;
        DpaSession s{d,d.rx,dpaCurrent(&d)};
        (void)s.open();
        assert(!s.wanted() && s.close() && !writes && unmapped==1);
        finish();
        reset();drop_at=i;
        DpaSession t{d,d.rx,dpaCurrent(&d)};
        assert(t.open()<0 && !t.close() && t.unknown && !unmapped && !writes);
        finish();
    }
    reset();
    DpaSession u{d,d.rx,dpaCurrent(&d)};
    assert(!u.open());
    fail_at=calls+2; // STOP succeeds, CLOSE is rejected
    assert(!u.close() && !unmapped);
    finish();
    puts("HES DP GPR playback, 24-bit endpoint, DMA bounds, 16 open/stop faults and close quarantine OK");
}
