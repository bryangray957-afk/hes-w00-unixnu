#include "HesAmpBus.inc"
void soundLog(int phase,int a=0,int b=0){
    native_audio_stats[0]=phase;
    char text[92];
    snprintf(text,sizeof text,"MARK DAILY SOUND %d %d %d",phase,a,b);
    hes_record(text);
}
#include "HesCodecVotes.h"
bool openSpeakerGraph(AudioCtx *a,AmpBus &bus,bool &codecSafe){
    uint8_t packet[GPR_MAX_PACKET];
#if HES_MIC_INPUT
    constexpr auto speakerBytes=kDmaBytes/2;
    static_assert(kSlots*kPeriodBytes<=speakerBytes && !(speakerBytes&16383u));
#else
    constexpr auto speakerBytes=kDmaBytes;
#endif
    const ArFormat pcm={kRate,16u,kChannels},wire={kRate,32u,kChannels};
    uint32_t status=0;
    codecSafe=false;
    HesCodecVotes votes{};
    bool clock=false,device=false,stream=false;
    auto cmd=[&](int step,unsigned op,uint32_t n){
        if(!n || !gprCmd(a,n,packet,op,&status)){
            soundLog(-step,status,op);
            return false;
        }
        return true;
    };
    auto vote=[&](unsigned block,bool on){
        return cmd(on?(block==AR_HW_MACRO?5:6):30,on?AR_OP_PRM_REQUEST:AR_OP_PRM_RELEASE,
                   ar_prm_vote(packet,sizeof packet,AR_PRM_IID,++a->token,block,on));
    };
    auto bitclock=[&](bool on){
        return cmd(on?7:30,on?AR_OP_PRM_REQUEST:AR_OP_PRM_RELEASE,
                   ar_prm_clock(packet,sizeof packet,AR_PRM_IID,++a->token,0x108,on?3072000:0));
    };
    // A timed-out command may have executed. Do not post a second mapping,
    // drop a vote underneath an unknown graph, or reuse its hardware.
    auto rollback=[&](){
        if(status==~0u)return false;
        auto close=[&](unsigned sg){
            return cmd(30,AR_OP_GRAPH_CLOSE,ar_graph_command(packet,sizeof packet,
                       kPort,++a->token,AR_OP_GRAPH_CLOSE,sg));
        };
        codecSafe=(!stream || close(AR_SG_PLAY)) && (!device || close(AR_SG_SPEAKER)) &&
                  (!clock || bitclock(false)) && votes.release(vote);
        return false;
    };
    // machine_dlkm.ko maps LPAIF_VA to index 4 (clock table 0x2ec).
    // The audio interface in the .117 ACDB is VA / PRIMARY / SD0.
    if(!votes.acquire(false,vote) || !bitclock(true))return rollback();
    clock=true;
    if(!bus.audioPins()){soundLog(-8);return rollback();}
    if(!cmd(9,AR_OP_GRAPH_OPEN,ar_open_speaker_device(packet,sizeof packet,kPort,++a->token)))return rollback();
    device=true;
    if(!cmd(10,AR_OP_SET_CFG,ar_config_speaker_device(packet,sizeof packet,kPort,++a->token,&wire)) ||
       !cmd(11,AR_OP_GRAPH_OPEN,ar_open_playback_stream(packet,sizeof packet,kPort,++a->token)))return rollback();
    stream=true;
    if(!cmd(12,AR_OP_SET_CFG,ar_config_playback_stream(packet,sizeof packet,kPort,++a->token,&pcm)) ||
       !cmd(13,AR_OP_SET_CFG,ar_config_playback_shmem(packet,sizeof packet,kPort,++a->token,&pcm)))return rollback();
    if(!gprCmd(a,ar_map(packet,sizeof packet,kPort,++a->token,a->dspAddr,speakerBytes),packet,AR_OP_MEM_MAP,&status)){
        if(!status || status==~0u){soundLog(-14,status,AR_OP_MEM_MAP);return false;}
        a->dspAddr=kLowDmaPa;
        if(!cmd(14,AR_OP_MEM_MAP,ar_map(packet,sizeof packet,kPort,++a->token,a->dspAddr,speakerBytes)))return rollback();
    }
    codecSafe=a->memHandle!=0;
    return codecSafe;
}
