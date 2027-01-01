// Drive the generated HES submitPeriod() from a simulated host.
// No bus, device, audio server, or output is ever opened.
#include <cassert>
#include <cstdio>
#include "HesPlayback.h"
#include "HesFs.h"
#include "ShengAudioReach.h"
#include "period-constants.inc"
struct AudioCtx {
    uint8_t *dmaVa;
    ShengAudioControl *ctl;
    int16_t *outSamples;
    unsigned memHandle,want,inFlight;
    uint64_t dspAddr;
    hes::pcm::Output<kSlots> playback;
    fs19::Filter filter;
};
static int native_audio_stats[16];
static void nanoseconds_to_absolutetime(uint64_t n,uint64_t *v){*v=n;}
static uint64_t mach_absolute_time(){return 1000;}
static void cacheClean(const void *,uint32_t bytes){assert(bytes==kPeriodBytes);}
static void notePeak(const int16_t *,uint32_t count){assert(count==960);}
static uint32_t issued;
static bool gprSend(AudioCtx *a,const uint8_t *p,unsigned len){
    GprPacket g{};
    assert(gpr_decode(p,len,&g)==GprOk && g.opcode==AR_OP_WRITE && g.token && g.payload_bytes==44);
    uint32_t payload[4];
    memcpy(payload,g.payload,sizeof payload);
    assert(payload[2]==a->memHandle && payload[3]==kPeriodBytes);
    uint64_t addr=payload[0]+(uint64_t(payload[1])<<32);
    assert(addr==a->dspAddr+(g.token%kSlots)*kPeriodBytes);
    issued=g.token;
    return true;
}
#include "period.inc"
extern "C" void testOutput(ShengAudioControl *control,int16_t *ring,unsigned n,int muted){
    alignas(16) static uint8_t dma[kDmaBytes];
    static AudioCtx a{};
    if(!a.ctl){
        a.dmaVa=dma;a.ctl=control;a.outSamples=ring;a.dspAddr=0x1afd00000ULL;
        a.memHandle=13;a.want=ShengAudioOutputRunning;
        a.playback.start(control,n);
        const auto before=control->out_consumed;
        static int16_t snapshot[SHENG_AUDIO_RING_FRAMES*2];
        memcpy(snapshot,ring,sizeof snapshot);
        unsigned warm[hes::pcm::warmup]{};
        memset(dma,0x5a,sizeof dma);
        for(auto &k:warm){
            assert(submitPeriod(&a,0,true));
            k=issued;
            for(unsigned i=0;i<kPeriodBytes;i++)assert(!dma[(issued%kSlots)*kPeriodBytes+i]);
        }
        assert(control->out_consumed==before &&
               !memcmp(snapshot,ring,sizeof snapshot));
        for(unsigned i=hes::pcm::warmup;i;i--){
            bool prime=false;
            assert(a.playback.complete(warm[i-1],&prime) && prime && !a.playback.complete(warm[i-1]));
            --a.inFlight;
        }
        hes::pcm::Output<kSlots> t{};
        t.serial=UINT32_MAX;
        for(unsigned i=1;i<=kSlots;i++)assert(t.acquire()==i);
        assert(!t.acquire() && !t.complete(0) && !t.complete(34));
        for(unsigned i=kSlots;i;i--)assert(t.complete(i) && !t.complete(i));
        t.acquire();t.start(control,n);
        assert(!t.complete(t.serial));
    }
    assert(submitPeriod(&a,n));
    assert(a.inFlight==1 && a.playback.complete(issued));
    assert(!a.playback.complete(issued));
    a.inFlight--;
    int16_t out[kPeriodFrames*2];
    memcpy(out,dma+(issued%kSlots)*kPeriodBytes,sizeof out);
    assert(control->out_consumed>=uint64_t(n+1)*kPeriodFrames);
    if(!muted)assert(out[0]>0 && out[1]<0);
    for(int sample:out){
        if(muted)assert(sample==0);
        assert(sample>=-8191 && sample<=8191);
    }
}
