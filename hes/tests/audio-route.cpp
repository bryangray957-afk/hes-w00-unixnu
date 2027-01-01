// Use the production packet encoders and route setup with a simulated DSP.
#include "HesPlayback.h"
#include "ShengAudioReach.h"
#include "period-constants.inc"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#define HES_MIC_INPUT 1
constexpr uint64_t kLowDmaPa=0xafd00000;
struct AmpBus {bool ok=true; bool audioPins(){return ok;}};
struct AudioCtx {uint32_t token=0,memHandle=0;uint64_t dspAddr=kLowDmaPa|(1ull<<32);};
static unsigned failStep,posted,unknownStep,denyClose;
static bool refuseLow;
static std::vector<unsigned> held;
static bool gprCmd(AudioCtx *a,unsigned n,const uint8_t *packet,uint32_t opcode,uint32_t *status){
    GprPacket h{};
    assert(gpr_decode(packet,n,&h)==GprOk && opcode==h.opcode && h.token==++posted);
    if(unknownStep==posted){*status=~0u;return false;}
    if(posted==failStep || (opcode==AR_OP_MEM_MAP && refuseLow && a->dspAddr==kLowDmaPa)){
        *status=2;return false;
    }
    *status=0;
    if(opcode==AR_OP_MEM_MAP){a->memHandle=17;return true;}
    if(opcode==AR_OP_PRM_REQUEST || opcode==AR_OP_GRAPH_OPEN){
        assert(posted<=6 && posted!=5);
        held.push_back(posted);
    }else if(opcode==AR_OP_PRM_RELEASE || opcode==AR_OP_GRAPH_CLOSE){
        assert(!held.empty());
        unsigned id=held.back();
        uint8_t ref[GPR_MAX_PACKET];
        unsigned length=0;
        if(id==3)length=ar_prm_clock(ref,sizeof ref,AR_PRM_IID,h.token,0x108,0);
        else if(id<=2)length=ar_prm_vote(ref,sizeof ref,AR_PRM_IID,h.token,id==2?AR_HW_DCODEC:AR_HW_MACRO,0);
        else length=ar_graph_command(ref,sizeof ref,kPort,h.token,AR_OP_GRAPH_CLOSE,id==6?AR_SG_PLAY:AR_SG_SPEAKER);
        assert(length==n && !memcmp(packet,ref,n));
        if(id==denyClose){*status=9;return false;}
        held.pop_back();
    }else assert(opcode==AR_OP_SET_CFG);
    return true;
}
static void soundLog(int,int=0,int=0){}
#include "speaker-setup.inc"
int main(){
    auto open=[](unsigned fail,unsigned timeout,bool pins=true,unsigned noRelease=0,bool second=true){
        failStep=fail;unknownStep=timeout;denyClose=noRelease;refuseLow=!second;
        posted=0;held.clear();
        AudioCtx ctx{};
        AmpBus bus{pins};
        bool safe=false;
        bool ok=openSpeakerGraph(&ctx,bus,safe);
        if(ok)assert(safe && ctx.memHandle==17 && held.size()==5);
        else if(noRelease)assert(!safe && !held.empty() && held.back()==noRelease);
        else if(timeout)assert(!safe && posted==timeout);
        else assert(safe && !ctx.memHandle && held.empty());
        return ok;
    };
    assert(open(0,0) && posted==9);
    assert(!open(0,0,false));
    for(unsigned n=1;n<=9;n++){
        assert(!open(n,0,true,0,false));
        assert(!open(0,n));
    }
    assert(open(9,0) && posted==10);
    assert(!open(9,10));
    for(unsigned n:{1,2,3,4,6})assert(!open(8,0,true,n));
    for(unsigned fail=0;fail<5;++fail){
        unsigned sends=0;
        auto send=[&](unsigned id,bool on){
            if(on)assert(id==(sends?AR_HW_DCODEC:AR_HW_MACRO));
            else assert(id==(!sends || sends==3 || fail==2?AR_HW_MACRO:AR_HW_DCODEC));
            return ++sends!=fail;
        };
        HesCodecVotes c{};
        assert(c.acquire(true,send) && c.release(send) && !sends);
        assert(c.acquire(false,send)==(!fail || fail>2));
        assert(c.release(send)==(fail<3));
        assert(c.macro==(fail>=3) && c.codec==(fail==3));
    }
    puts("HES AudioReach playback rollback, unknown DMA, isolated mic-only and borrowed codec clocks OK");
}
