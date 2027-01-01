// Deterministic GLINK / HAL interleavings against the production callbacks.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
using event_t=void *;
struct ArAnswer {unsigned token;};
struct AudioCtx {
    uint32_t wakeSeq;
    int *rxSpin;
    ArAnswer rxRing[32];
    uint32_t rxHead,rxCount,want,adspUp;
    bool graphReady;
};
static AudioCtx audio,*gAudio=&audio;
static int lock;
static int native_audio_stats[16];
constexpr unsigned ShengAudioStartOutput=7,ShengAudioStopOutput=8,ShengAudioOutputRunning=2;
constexpr unsigned THREAD_UNINT=0,THREAD_WAITING=1,THREAD_AWAKENED=2;
constexpr unsigned THREAD_CONTINUE_NULL=0,kMillisecondScale=1000000;
static uint64_t now,deadline;
static bool armed,held;
static unsigned notifications,blocks,cancels,before,after,inBlock;
static void inject(unsigned &stage);
static void IOSimpleLockLock(int *p){assert(!held && p==&lock);held=true;}
static void IOSimpleLockUnlock(int *p){assert(held && p==&lock);held=false;}
static uint64_t mach_absolute_time(){return now;}
static void clock_interval_to_deadline(unsigned ms,unsigned scale,uint64_t *end){
    assert(scale==kMillisecondScale);*end=now+ms;
}
static int current_thread(){return 1;}
static void thread_wakeup(event_t e){
    assert(!held && e==&audio.wakeSeq);
    armed=false;++notifications;
}
static unsigned assert_wait_deadline(event_t e,unsigned mode,uint64_t end){
    assert(!held && !armed && e==&audio.wakeSeq && mode==THREAD_UNINT);
    inject(before);
    deadline=end;armed=true;
    inject(after);
    return THREAD_WAITING;
}
static int clear_wait(int id,unsigned cause){
    assert(!held && id==1 && cause==THREAD_AWAKENED);
    ++cancels;armed=false;return 0;
}
static int thread_block(unsigned cont){
    assert(!held && cont==THREAD_CONTINUE_NULL);
    ++blocks;
    inject(inBlock);
    if(armed){armed=false;now=deadline;}
    return 0;
}
static void IOLog(const char *,int){}
enum {ArBad=-1};
static int ar_parse(const uint8_t *data,uint32_t len,ArAnswer *out){
    if(!data || !len)return ArBad;
    out->token=*data;return 0;
}
#include "audio-callbacks.inc"

static void inject(unsigned &stage){
    unsigned op=stage;stage=0;
    if(!op)return;
    if(op==1)assert(!sheng_audio_request(ShengAudioStartOutput));
    if(op==2)assert(!sheng_audio_request(ShengAudioStopOutput));
    if(op==3){const uint8_t v=93;onAdspRx(gAudio,&v,1);}
    if(op==4)onAdspState(gAudio,0);
    if(op==5){++now;wakeAudio(gAudio);inBlock=5;}
}
static void reset(){
    audio={};audio.rxSpin=&lock;audio.graphReady=true;audio.adspUp=1;
    now=37;before=after=inBlock=blocks=cancels=notifications=0;
    assert(!held && !armed);
}
int main(){
    ArAnswer a{};
    for(unsigned op=1;op<=4;++op)for(unsigned where=0;where<4;++where){
        reset();audio.want=op==2?ShengAudioOutputRunning:0;
        if(!where)audio.wakeSeq=UINT32_MAX;
        const auto seq=audioSeen(gAudio);
        assert(!nextAnswer(gAudio,a,0) && !blocks);
        unsigned early=0;
        unsigned *slots[]={&early,&before,&after,&inBlock};
        *slots[where]=op;
        inject(early);
        waitPlayback(gAudio,seq,100);
        assert(now==37 && notifications==1 && !held && !armed);
        assert(blocks==(where==3) && cancels==(where==1 || where==2));
        if(op==1)assert(audio.want==ShengAudioOutputRunning);
        if(op==2)assert(!audio.want);
        if(op==3)assert(nextAnswer(gAudio,a,0) && a.token==93);
        if(op==4)assert(!audio.adspUp && !nextAnswer(gAudio,a,200));
    }
    reset();waitPlayback(gAudio,audioSeen(gAudio),100);assert(now==137 && blocks==1);
    reset();after=1;inBlock=3;
    assert(nextAnswer(gAudio,a,200) && a.token==93 && now==37 && cancels==1 && blocks==1);
    reset();inBlock=5;
    assert(!nextAnswer(gAudio,a,15) && now==52 && blocks==15);
    reset();audio.graphReady=false;
    assert(sheng_audio_request(ShengAudioStartOutput)==-1 && !audio.want && !notifications);
    audio.graphReady=true;
    assert(sheng_audio_request(91)==-1 && !notifications);
    onAdspRx(gAudio,nullptr,0);assert(!notifications);
    for(unsigned n=0;n<64;++n){
        for(uint8_t i=1;i<=33;i++)onAdspRx(gAudio,&i,1);
        assert(audio.rxCount==32);
        for(unsigned i=1;i<=32;i++)assert(nextAnswer(gAudio,a,0) && a.token==i);
        assert(!nextAnswer(gAudio,a,0) && !blocks && !held);
    }
    puts("HES audio 16 wake races, counter wrap, deadline, stop, ADSP loss and 2048 ordered replies OK");
}
