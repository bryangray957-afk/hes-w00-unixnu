// Exercise AudioReach response routing with Sheng's actual packet codecs.
#include "HesPlayback.h"
#include "ShengAudioReach.h"
#include "period-constants.inc"
#include <cassert>
#include <cstdio>

struct AudioCtx {
    uint32_t token=0,adspUp=1,inFlight=0,memHandle=0;
    bool running=false;
    uint64_t dspAddr=0x1afd00000ull;
    hes::pcm::Output<kSlots> playback{};
};
static uint64_t tick;
static unsigned sent,readAt,count;
static int native_audio_stats[16];
static ArAnswer answers[20];
static uint64_t nowMs(){return tick;}
static void IOSleep(uint32_t ms){tick+=ms;}
static bool gprSend(AudioCtx *,const uint8_t *,unsigned){++sent;return true;}
static bool nextAnswer(AudioCtx *,ArAnswer &a,unsigned timeout){
    if(readAt==count){tick+=timeout;return false;}
    ++tick;a=answers[readAt++];return true;
}
#include "HesAudioReply.inc"

static ArAnswer &answer(GprPacket req,uint32_t op,uint32_t v=0,uint32_t w=0,
                        uint32_t h=0,uint32_t status=0){
    GprPacket r{};
    r.src_domain=req.dst_domain;r.dst_domain=req.src_domain;
    r.src_port=req.dst_port;r.dst_port=req.src_port;
    r.token=req.token;r.opcode=op;
    uint32_t data[]={v,w,h,status};
    uint8_t encoded[GPR_MAX_PACKET];
    auto bytes=gpr_encode(encoded,sizeof encoded,&r,data,
        op==AR_OP_WRITE_DONE?16:op==GPR_OP_BASIC_RESULT?8:4);
    assert(bytes && count<20);
    auto &a=answers[count++];
    assert(ar_parse(encoded,bytes,&a)>0);
    return a;
}
static GprPacket decode(uint8_t *p,uint32_t n){
    GprPacket command{};
    assert(gpr_decode(p,n,&command)==GprOk);
    count=readAt=0;
    return command;
}
int main(){
    AudioCtx a;
    uint8_t packet[GPR_MAX_PACKET];
    unsigned status=0;
    auto n=ar_map(packet,sizeof packet,kPort,11,a.dspAddr,kDmaBytes);
    auto c=decode(packet,n);
    answer(c,AR_OP_MEM_MAP_DONE,1).token--;
    answer(c,AR_OP_MEM_MAP_DONE,2).src_domain++;
    answer(c,AR_OP_MEM_MAP_DONE,3).dst_domain++;
    answer(c,AR_OP_MEM_MAP_DONE,4).src_port++;
    answer(c,AR_OP_MEM_MAP_DONE,5).dst_port++;
    answer(c,GPR_OP_BASIC_RESULT,AR_OP_GRAPH_OPEN,41);
    answer(c,GPR_OP_BASIC_RESULT,AR_OP_MEM_MAP);
    answer(c,AR_OP_MEM_MAP_DONE,42);
    assert(gprCmd(&a,n,packet,AR_OP_MEM_MAP,&status) && a.memHandle==42 && !status);
    assert(readAt==count && sent==1);
    c=decode(packet,n);answer(c,GPR_OP_BASIC_RESULT,AR_OP_MEM_MAP);
    auto begin=tick;
    assert(!gprCmd(&a,n,packet,AR_OP_MEM_MAP) && a.memHandle==42 && tick-begin==2000);
    c=decode(packet,n);answer(c,AR_OP_MEM_MAP_DONE,0);
    assert(!gprCmd(&a,n,packet,AR_OP_MEM_MAP) && a.memHandle==42);
    c=decode(packet,n);answer(c,GPR_OP_BASIC_RESULT,AR_OP_MEM_MAP,7);
    assert(!gprCmd(&a,n,packet,AR_OP_MEM_MAP,&status) && status==7 && a.memHandle==42);
    auto sends=sent;
    assert(!gprCmd(&a,n,packet,AR_OP_PRM_REQUEST) && !gprCmd(&a,n-1,packet,AR_OP_MEM_MAP));
    a.adspUp=0;assert(!gprCmd(&a,n,packet,AR_OP_MEM_MAP) && !dspReady(&a));a.adspUp=1;
    assert(sent==sends);
    n=ar_prm_clock(packet,sizeof packet,AR_PRM_IID,12,0x108,3072000);
    c=decode(packet,n);
    answer(c,AR_OP_PRM_REQUEST_DONE,10).token--;
    answer(c,AR_OP_PRM_REQUEST_DONE,0);
    assert(gprCmd(&a,n,packet,AR_OP_PRM_REQUEST) && readAt==2);
    GprPacket spf{};
    spf.src_domain=GPR_DOMAIN_APPS;spf.dst_domain=GPR_DOMAIN_ADSP;
    spf.src_port=kPort;spf.dst_port=GPR_PORT_APM;spf.token=1;
    count=readAt=0;
    answer(spf,GPR_OP_APM_SPF_STATE,1).token--;
    answer(spf,GPR_OP_APM_SPF_STATE,0);
    ++spf.token;
    answer(spf,GPR_OP_APM_SPF_STATE,1);
    assert(dspReady(&a) && readAt==3 && a.token==2);
    // Two DMA replies in reverse order interleaved with graph stop. The first
    // one is duplicated. Other packets carry a wrong endpoint or DMA address.
    n=ar_graph_command(packet,sizeof packet,kPort,14,AR_OP_GRAPH_STOP,AR_SG_PLAY);
    c=decode(packet,n);
    const auto one=a.playback.acquire(),two=a.playback.acquire();
    a.inFlight=2;
    auto done=[&](unsigned ticket)->ArAnswer &{
        auto r=c;r.token=ticket;r.dst_port=AR_IID_PLAY_SHMEM;
        uint64_t addr=a.dspAddr+(ticket%kSlots)*kPeriodBytes;
        return answer(r,AR_OP_WRITE_DONE,uint32_t(addr),uint32_t(addr>>32),42);
    };
    auto &wrong=done(one);++wrong.src_port;assert(!playbackReply(&a,wrong));
    auto &old=done(one);old.address+=4096;assert(!playbackReply(&a,old));
    auto &moved=done(two);++moved.handle;assert(!playbackReply(&a,moved));
    done(two);done(two);done(one);
    answer(c,GPR_OP_BASIC_RESULT,AR_OP_GRAPH_STOP);
    assert(gprCmd(&a,n,packet,AR_OP_GRAPH_STOP) && !a.inFlight && native_audio_stats[5]==2);
    puts("HES GPR identity, ACK vs handle, stale commands, SPF retry, PRM and DMA drain OK");
}
