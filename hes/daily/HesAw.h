#pragma once
#include <stdint.h>
#include <string.h>
#include "HesHapticWave.h"

namespace hes { namespace aw {
constexpr uint8_t address(unsigned side){return side?0x5bu:0x5au;} // right, left
constexpr unsigned resetPin(unsigned side){return side?215:216;}
constexpr unsigned irqPin(unsigned side){return side?95:99;}
constexpr uint32_t padMask=(1u<<13)|0x3ffu;
inline bool pad(uint32_t ctrl,unsigned function,uint32_t &out){
    if(ctrl==~0u || (function!=1 && function!=2))return false;
    const unsigned old=(ctrl>>2)&15;
    if((old && old!=function) || (!old && (ctrl&0x200)))return false;
    out=(ctrl&~padMask)|(1u<<13)|(1u<<6)|(function<<2)|3u;
    return true;
}
// Only the two reset GPIOs have mux 11 (egpio) in pinctrl-canoe.
// Restore exactly the bits claimed, including AP ownership when present.
inline bool resetPad(unsigned side,uint32_t cfg,uint32_t &mask,uint32_t &out){
    const unsigned mux=(cfg>>2)&15u;
    const bool egpio=cfg&0x800u;
    if(side>1 || cfg==~0u || (mux && !(egpio && mux==11)))return false;
    mask=0x3ffu|(egpio?0x1000u:0);
    out=0x200u|(mask&0x1000u);
    return true;
}
// gcc-canoe .117, QUP4 SE3. Keep the existing RCG and its parent;
// adapt only the local serial divider. Non-XO timings use the stock
// 400 kHz counters at at most 9.6 MHz. Unknown firmware is untouched.
inline unsigned serialDiv(uint32_t cfg,uint32_t m,uint32_t n){
    const unsigned v=cfg&0x371fu;
    if(v<=1)return 1;
    if(v==0x609)return 7;   // 60 MHz
    if(v==0x607)return 8;   // 75 MHz
    if(v==0x111)return 7;   // 66 2/3 MHz
    if(v==0x10b)return 11;  // 100 MHz
    if(v!=0x2601)return 0;
    struct Fraction {unsigned num,den,div;};
    constexpr Fraction rates[]={{384,15625,1},{768,15625,2},{1536,15625,4},
        {8,75,4},{4,25,5},{64,375,6},{4,15,9},{8,25,10}};
    m&=0xffffu;
    for(const auto &r:rates)if(m==r.num && ((~n)&0xffffu)+m==r.den)return r.div;
    return 0;
}
constexpr bool family(uint16_t id){
    return id==0x9360 || id==0x9370 || id==0x9380 || id==0x9371 || id==0x9381;
}
constexpr bool seriesS(uint16_t id){return id==0x9371 || id==0x9381;}
constexpr unsigned samples=0x096eu-0x0811u+1u;
constexpr unsigned durationMs=(samples+23u)/24u;
static_assert(sizeof hesAwWave==1098 && durationMs==15,".117 waveform");
enum class Event : uint8_t { None=1, Stop=2, Click=3 };
// Only a single, short waveform can be selected by the HID controller.
// No raw register, continuous-mode, calibration or boost-voltage interface.
struct ProbeSet {
    unsigned remaining=3;
    unsigned attempts[2]={};
    unsigned identified=0,publications[2]={},deferTicks[2]={};
    bool wanted(unsigned side)const{return side<2 && (remaining&(1u<<side));}
    bool verified(unsigned side)const{return side<2 && (identified&(1u<<side));}
    bool due(unsigned side){
        if(!wanted(side))return false;
        if(!deferTicks[side])return true;
        --deferTicks[side];return false;
    }
    void finish(unsigned side,bool busBusy){
        if(!wanted(side) || verified(side))return;
        // Only pre-reset deferrals can be retried. An unknown part,
        // or a failed reset is terminal this boot.
        ++attempts[side];
        if(!busBusy || attempts[side]>=3)remaining&=~(1u<<side);
    }
    void identify(unsigned side){
        if(!wanted(side) || verified(side))return;
        ++attempts[side];
        identified|=1u<<side;
    }
    void publish(unsigned side,bool ok){
        if(!wanted(side) || !verified(side))return;
        if(ok){remaining&=~(1u<<side);return;}
        // Retry publication only. No reset or waveform is ever replayed.
        if(publications[side]<4)++publications[side];
        deferTicks[side]=publications[side]<3?0:(publications[side]==3?4:29);
    }
};
struct Request {
    Event event;
    uint8_t level;
    bool parse(uint8_t command,uint8_t intensity){
        if(command<1 || command>3 || intensity>100)return false;
        event=Event(command);
        if(event==Event::Click && !intensity)event=Event::Stop;
        level=intensity;
        return true;
    }
};
template<class Bus> struct Device {
    Bus &b;
    unsigned side;
    uint16_t id=0;
    bool loaded=false;
    unsigned count=0;
    unsigned probeStatus=0;
    bool read(uint8_t reg,uint8_t &v){return b.read(address(side),reg,&v,1);}
    bool put(uint8_t reg,uint8_t v){return b.write(address(side),reg,&v,1);}
    bool field(uint8_t reg,uint8_t keep,uint8_t bits){
        uint8_t v=0;
        return read(reg,v) && put(reg,uint8_t((v&keep)|bits));
    }
    bool probe(){
        id=0;loaded=false;
        uint8_t zero=0,chip[2]={},test=0;
        probeStatus=1;
        if(side>=2 || !read(0,zero))return false;
        probeStatus=2;
        if(zero&0x7c)return false;
        probeStatus=3;
        if(!b.read(address(side),0x57,chip,sizeof chip))return false;
        const auto device=uint16_t((unsigned(chip[0])<<8)|chip[1]);
        probeStatus=4;
        if(!family(device))return false;
        probeStatus=5;
        if(!read(seriesS(device)?0x67:0x64,test))return false;
        probeStatus=6;
        if(!(test&0x80))return false;
        id=device;probeStatus=0;
        return true;
    }
    bool readFailed()const{return probeStatus==1 || probeStatus==3 || probeStatus==5;}
    // GLBRD5[3:0] is the actual playback state. GO acknowledgement,
    // transition states and brake alone do not prove a RAM start.
    bool observe(uint8_t &state){
        if(!family(id) || !loaded || !count || !read(0x3f,state))return false;
        state&=15;
        return true;
    }
    static bool playing(uint8_t state){return state==7;}
    bool idle(){
        uint8_t state=0;
        return read(0x3f,state) && (state&15)==0;
    }
    bool ram(bool enable){
        if(!field(0x45,0xfb,enable?4:0))return false;
        if(enable)b.delay(550);
        return true;
    }
    bool stop(){
        if(!family(id))return false;
        if(seriesS(id)){
            if(!put(9,2))return false;
        }else{
            // Non-S part: GO with PLAY_MODE=STOP, then leave RAMINIT.
            const bool sent=ram(true) && field(8,0xfc,3) && put(9,1);
            if(!ram(false) || !sent)return false;
        }
        for(unsigned i=0;i<12;i++){
            if(idle())return true;
            b.delay(550);
        }
        return false;
    }
    // Both .117 actuators report 0x9380 and gain 128. Use at most half
    // that setting for a single 15 ms pulse in battery bypass. Other
    // device IDs retain the earlier, lower ceiling.
    unsigned limit()const{return id==0x9380?64:32;}
    uint8_t gain(unsigned intensity)const{
        return intensity<=100?uint8_t((intensity*limit()+99)/100):0;
    }
    bool setup9380(){
        if(id!=0x9380)return true;
        // .117 misc_para_init, verified against the two actual devices.
        // Select only the address which just acknowledged its own ID.
        if(!put(0x47,address(side)) || !field(0x46,0xfe,1) ||
           !field(0x18,0x7f,0) || !field(0x1c,0xf0,2) || !put(0x21,8) ||
           !field(0x48,0x7f,0) || !put(0x4a,0xbf) || !put(0x4b,0x32) ||
           !field(0x4d,0x8f,0x30))return false;
        // The trim window must close on every failure, including an
        // ambiguous ACK. Never play until the closure is read back.
        const uint8_t pair[]={0x1c,0x0e};
        const bool done=put(0x5e,0x7d) && field(0x56,0xfc,0) &&
            b.write(address(side),0x6f,pair,2) && put(0x72,3) &&
            put(0x77,0x80) && put(0x7d,0x41);
        uint8_t lock=0xff,v=0;
        if(!put(0x5e,0) || !read(0x5e,lock) || lock){
            (void)put(0x5e,0);
            return false;
        }
        return done && read(0x47,v) && v==address(side) &&
            read(0x4b,v) && v==0x32 && read(0x4d,v) && (v&0x70)==0x30 &&
            read(0x6f,v) && v==pair[0] && read(0x70,v) && v==pair[1] &&
            read(0x72,v) && v==3 && read(0x77,v) && v==0x80 && read(0x7d,v) && v==0x41;
    }
    bool load(){
        loaded=false;
        if(!family(id) || !idle() || !setup9380())return false;
        // .117 container_update uses address 0x800, AE = 0x400, AF = 0x600.
        // Write the complete table and compare every byte before leaving
        // RAMINIT. Chunking is bounded by the polled SE22 FIFO helper.
        constexpr uint8_t pos[]={8,0},thresholds[]={0x46,0,0};
        const uint8_t addr=address(side);
        uint8_t buf[32]={};
        bool ok=ram(true) && b.write(addr,0x2f,thresholds,3) && b.read(addr,0x2f,buf,3) &&
            !memcmp(buf,thresholds,3) && field(0x2d,0xe0,8) && put(0x2e,0) && b.write(addr,0x40,pos,2);
        for(unsigned i=0;ok && i<sizeof hesAwWave;i+=sizeof buf){
            unsigned n=sizeof hesAwWave-i;
            if(n>sizeof buf)n=sizeof buf;
            ok=b.write(addr,0x42,hesAwWave+i,n);
        }
        if(ok)ok=b.write(addr,0x40,pos,2);
        for(unsigned i=0;ok && i<sizeof hesAwWave;i+=sizeof buf){
            unsigned n=sizeof hesAwWave-i;
            if(n>sizeof buf)n=sizeof buf;
            ok=b.read(addr,0x42,buf,n) && !memcmp(buf,hesAwWave+i,n);
        }
        if(!ram(false) || !ok)return false;
        // Divisor 24 in get_theory_time. No sequencer looping. Use the
        // chip's battery bypass mode at low gain, leaving protections intact.
        // A warm handoff may leave STANDBY latched. Clear just that
        // request while idle. The internal oscillator drives RAM playback.
        // .117 aw8693x_misc_para_init programs SYSCTRL4[0] from the
        // board's one-byte gain_bypass property. The S variant has a
        // separate DT key which this board does not specify.
        const bool s=seriesS(id);
        loaded=field(0x45,0xdf,0) && field(0x46,s?0x9d:0x9c,s?0:1) && put(0x0a,1) && put(0x0b,0) &&
            field(0x12,0x0f,0) && field(8,0xf8,0) && field(6,0xdf,0) &&
            (seriesS(id)?field(0x4d,0x7f,0):field(0x4c,0xbf,0));
        return loaded;
    }
    bool start(uint8_t gain){
        if(!family(id) || !gain || gain>limit() || (!loaded && !load()) || !idle())return false;
        uint8_t seq=0,end=0,loop=0,pwm=0,mode=0,boost=0,volume=0,sys=0;
        if(!read(0x45,sys) || (sys&0x24) || !put(7,gain) || !read(7,volume) || volume!=gain ||
           !read(0x0a,seq) || seq!=1 || !read(0x0b,end) || end ||
           !read(0x12,loop) || (loop&0xf0) || !read(0x46,pwm) || (pwm&0x62) ||
           (!seriesS(id) && !(pwm&1)) ||
           !read(8,mode) || (mode&7) || !read(6,boost) || (boost&0x20)){
            loaded=false;
            return false;
        }
        if(!put(9,1)){loaded=false;return false;}
        count++;
        return true;
    }
};
}}
