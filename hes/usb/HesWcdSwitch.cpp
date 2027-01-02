// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "HesGeniWire.h"
#include "../daily/HesGeniClock.h"
extern "C" void hes_record(const char *);
#include "HesWcdSwitch.h"
#include "HesWcdAux.h"
#include "HesWcdPins.h"
namespace {
using namespace hes;
// Kept by the role worker until the next device connection. Only
// protocol/ownership flags and switch controls, no codec or EDID payload.
struct SwitchTrace {
    enum Step : unsigned { None, Map, Vote, Halt, Source, Busy, Firmware, Pad, Pull,
        Lines, Save, Prepare, Read, Write, Check, Ready, Ownership };
    unsigned step=0,detail=0,rcg=0,flags=0,pads=0,io=0,reg=0,mg=0;
    bool stop(Step why,unsigned v=0){step=why;detail=v;return false;}
};
struct WcdHistory {
    SwitchTrace sample{};
    unsigned count=0,reports=0;
    void save(const SwitchTrace &t){
        if(reports!=2)count=0;
        sample=t;if(count!=~0u)++count;
        // A USB reset can discard the first batch of device records.
        // Keep one spare copy, superseded by the next real operation.
        reports=2;
    }
    void report(unsigned kind){
        if(!reports)return;
        const auto &s=sample;
        char line[144];
        snprintf(line,sizeof line,"MARK DAILY WCDPATH %u %u %u %u %u %u %u %u %u %u",
            kind,count,s.step,s.detail,s.rcg,s.flags,s.pads,s.io,s.reg,s.mg);
        hes_record(line);--reports;
    }
};
// Keep setup and undo separate: a successful teardown must never erase
// the original failed switch transaction.
static WcdHistory history[4];
// Preserve the board values, never a stack GeniIo context or a stale
// MMIO mapping, while a late transfer still owns the shared engine.
struct WcdLease {
    static constexpr uint8_t address=0x0e;
    // Verified against gcc-canoe::wrap_1 and s3 clock descriptors and
    // pinctrl-canoe::gpio44/45 (qup1_se3_l0 and l1, function 1).
    static constexpr unsigned votes=(15u<<18)|(1u<<25),mask=0x23ff;
    static constexpr unsigned offsets[]={GENI_CLK_CFG,GENI_SCL_COUNTERS,GENI_DMA_MODE,
        GENI_TX_PACK0,GENI_TX_PACK1,GENI_RX_PACK0,GENI_RX_PACK1,GENI_BYTE_GRAN,
        GENI_TX_WATERMARK,GENI_RX_WATERMARK,GENI_RX_RFR_WATERMARK,GENI_TX_LEN,
        GENI_RX_LEN,GENI_M_IRQ_EN,GENI_SE_IRQ_EN};
    unsigned granted=0,claimed=0;
    uint32_t original[sizeof(offsets)/sizeof(offsets[0])]{},pads[2]{};
    bool borrowed=false,software=false;
    unsigned outputs[2]{},clockCfg=0,m=0,n=0;
    // Pulls can be installed before muxing GPIO inputs. Track each
    // successful intermediate claim so partial changes can be unwound.
    uint32_t mine[2]{},bias[2]{};
    unsigned uncertain=0;
    unsigned latch=0;
    bool pending() const {return borrowed || granted || claimed;}
};
static WcdLease delayed;
struct WcdWire : GeniWire, WcdLease {
    IoWindow gcc{},ahb{},se{},pins[2]{};
    SwitchTrace trace{};
    unsigned page=0;
    bool stableClock() const {
        if(se.read(0x2a0)&1 || se.read(0x2a4)!=clockCfg)return false;
        if((clockCfg&0x371fu)==0x2601 &&
           (se.read(0x2a8)!=m || se.read(0x2ac)!=n))return false;
        return !(se.read(0x2a0)&1);
    }
    unsigned busyFlags() const {
        return (unsigned(bool(regs.read(GENI_STATUS)&0x1003)) |
            (unsigned(bool(regs.read(GENI_DMA_MODE)&1))<<1) |
            (unsigned(bool(GENI_TX_FIFO_WORDS(regs.read(GENI_TX_FIFO_STATUS))))<<2) |
            (unsigned(bool(GENI_RX_FIFO_WORDS(regs.read(GENI_RX_FIFO_STATUS))))<<3) |
            (unsigned(bool(regs.read(0xe18)&15))<<4) |
            (unsigned(bool(regs.read(GENI_M_IRQ_STATUS)))<<5));
    }
    static void pause(unsigned us){
        if(us>=1000)IOSleep((us+999)/1000);
        else IODelay(us);
    }
    bool quiet()const{
        // Refuse an active owner, FIFO contents, DMA/GSI or pending IRQ.
        return !busyFlags();
    }
    bool free()const{return software && claimed==2 && quiet() && sample(true) && sample(false);}
    bool sample(bool clock)const{
        unsigned word=pins[unsigned(clock)].read(4);
        return word!=~0u && (word&1);
    }
    bool pull(bool clock,bool low){
        auto &pad=pins[unsigned(clock)];
        const unsigned data=pad.read(4);
        if(data==~0u || (data&2) || (pad.read(0)&(mask&~0x200u))!=0x2003)return false;
        return pad.update(0,0x200,low?0x200u:0u);
    }
    bool connect(){
        return gcc.map(0x152000) && ahb.map(0x123000) && se.map(0x118000) &&
           regs.map(0xa8c000,0x4000) && pins[0].map(0xf12c000) && pins[1].map(0xf12d000);
    }
    bool clocks()const{
        return !((ahb.read(0x140)|ahb.read(0x144)|ahb.read(0x148)|
                  ahb.read(0x15c)|se.read(0x290))>>31);
    }
    bool init(){
        using T=SwitchTrace;
        if(!connect())return trace.stop(T::Map);
        if(!hes_gcc_update(gcc.base,8,votes,votes,&granted))return trace.stop(T::Vote);
        bool on=clocks();
        if(!on){IOSleep(1);on=clocks();}
        if(!on)return trace.stop(T::Halt);
        clockCfg=se.read(0x2a4);trace.rcg=clockCfg&0x371fu;
        m=se.read(0x2a8);n=se.read(0x2ac);
        const unsigned div=serialDiv(clockCfg,m,n);
        if(!div || !stableClock())return trace.stop(T::Source);
        // Do not consume IRQs, cancel DMA, or seize a non-I2C engine.
        const unsigned busy=busyFlags();
        if(busy)return trace.stop(T::Busy,busy);
        const unsigned rev=regs.read(GENI_FW_REVISION),disable=regs.read(GENI_IF_DISABLE);
        const unsigned protocol=(rev>>8)&255;
        trace.flags=protocol|((disable&1u)<<8);
        if(rev==~0u || disable==~0u || (protocol && protocol!=GENI_PROTO_I2C))
            return trace.stop(T::Firmware);
        software=protocol==0 || (disable&1);
        for(unsigned i=0;i<2;i++){
            pads[i]=pins[i].read(0);
            const unsigned fn=(pads[i]>>2)&15;
            outputs[i]=pins[i].read(4);
            trace.pads|=(pads[i]&0x3fff)<<(16*i);
            trace.io|=(outputs[i]&3)<<(2*i);
            if(pads[i]==~0u || outputs[i]==~0u || fn>1 || (!fn && (pads[i]&0x200)) ||
               ((pads[i]&0x1800)==0x800))return trace.stop(T::Pad,i);
        }
        if(!stableClock() || !quiet())return trace.stop(T::Busy,64);
        // The .117 sleep state is two GPIO inputs with no guaranteed
        // pull. Apply *only* the active bias first to released inputs.
        // Never emit a clock or even change the mux on a held-low line.
        for(unsigned i=0;i<2;i++){
            const unsigned cfg=pads[i];
            if(pins[i].read(0)!=cfg)return trace.stop(T::Pad,2+i);
            mine[i]=cfg;++claimed;
            if(!(cfg&0x23c)){
                mine[i]=(cfg&~0x2003u)|0x2003;
                if(!pins[i].update(0,0x2003,mine[i]))return trace.stop(T::Pull,i);
            }
        }
        for(unsigned pass=0;pass<2;pass++){
            IODelay(10);
            const unsigned levels=unsigned(sample(false))|(unsigned(sample(true))<<1);
            trace.io|=levels<<(4+2*pass);
            if(levels!=3 || !quiet() || !stableClock())return trace.stop(T::Lines,pass);
        }
        for(unsigned i=0;i<2;i++){
            if(pins[i].read(0)!=mine[i])return trace.stop(T::Pad,4+i);
            if(software){
                latch|=1u<<i;
                if(!pins[i].update(4,2,0))return trace.stop(T::Pull,2+i);
            }
            // A refused mux write can leave the intermediate pull in
            // place. Accept it only while this exact write is uncertain.
            bias[i]=mine[i];uncertain|=1u<<i;
            mine[i]=(mine[i]&~mask)|(software?0x2003:0x2007);
            if(!pins[i].update(0,mask,mine[i]))return trace.stop(T::Pull,4+i);
            uncertain&=~(1u<<i);
        }
        IODelay(10);
        if(!sample(false) || !sample(true) || !quiet() || !stableClock())return trace.stop(T::Lines,2);
        if(software){trace.step=T::Check;return true;}
        unsigned index=0;
        for(unsigned off:offsets){
            const unsigned x=regs.read(off);
            if(x==~0u)return trace.stop(T::Save,index);
            original[index++]=x;
        }
        if(!idle() || !stableClock() || !quiet())return trace.stop(T::Busy,65);
        borrowed=true;
        // For XO use the stock 400 kHz timing (divider 2). All other
        // known sources keep their RCG and only adjust the local divider.
        if(!prepare(address,400,trace.rcg<=1?0:div))return trace.stop(T::Prepare,div);
        trace.step=T::Check;return true;
    }
    bool get(uint8_t off,uint8_t &v){
        if(!stableClock())return fault(false,off,1);
        const bool ok=software?hesusb::WcdPins<WcdWire>{*this}.transfer(off,v,true):read(address,off,&v,1);
        if(!ok)return fault(false,off,2);
        if(!off)page=v;
        if(page==4 && off==7)trace.mg=v;
        return true;
    }
    bool put(uint8_t off,uint8_t v){
        if(!stableClock())return fault(true,off,1);
        const bool ok=software?hesusb::WcdPins<WcdWire>{*this}.transfer(off,v,false):write(address,off,&v,1);
        return ok || fault(true,off,2);
    }
    bool fault(bool writing,uint8_t off,unsigned reason){
        if(trace.step==SwitchTrace::Check){
            trace.reg=off && page<=4?(page<<8)|off:0;
            trace.stop(writing?SwitchTrace::Write:SwitchTrace::Read,reason);
        }
        return false;
    }
    bool restore(){
        if((claimed || borrowed) && !clocks())return false;
        for(unsigned i=0;i<claimed;i++){
            const unsigned now=pins[i].read(0);
            const unsigned owned=(latch&(1u<<i))?mask&~0x200u:mask;
            const bool intermediate=(uncertain&(1u<<i)) && (now&mask)==(bias[i]&mask);
            if(now==~0u || ((now&mask)!=(pads[i]&mask) && !intermediate &&
               (now&owned)!=(mine[i]&owned)))return false;
        }
        if(borrowed){
            // wait() already issued CANCEL/ABORT on transfer failure.
            // A late retire must not release another user's clock or pins.
            if(!stableClock())return false;
            for(unsigned i=0;i<20 && !idle();++i)IODelay(10);
            if(!idle() || (regs.read(GENI_STATUS)&0x1003) ||
               (regs.read(GENI_DMA_MODE)&1) || (regs.read(0xe18)&15))return false;
            unsigned i=0;
            for(unsigned off:offsets)regs.write(off,original[i++]);
            borrowed=false;
        }
        while(claimed){
            const unsigned i=claimed-1;
            if(!pins[i].update(0,mask,pads[i]))return false;
            if((latch&(1u<<i)) && !pins[i].update(4,2,outputs[i]))return false;
            --claimed;
        }
        if(granted && !hes_gcc_update(gcc.base,8,granted,0,nullptr))return false;
        granted=0;
        return true;
    }
    bool report(unsigned kind,bool ok,unsigned check=0,unsigned reg=0){
        const bool clean=finish();
        if(trace.step==SwitchTrace::Check){
            trace.step=ok?SwitchTrace::Ready:SwitchTrace::Check;
            trace.detail=check;trace.reg=reg;
        }
        if(!clean)trace.flags|=512;
        history[kind].save(trace);
        return clean;
    }
    bool finish(){
        const bool clean=restore();
        delayed=static_cast<const WcdLease &>(*this);
        return clean;
    }
    static bool retire(){
        if(!delayed.pending())return true;
        WcdWire prior;
        if(!prior.connect())return false;
        static_cast<WcdLease &>(prior)=delayed;
        return prior.finish();
    }
};
hesusb::WcdSwitch path;
hesusb::WcdAux aux;
unsigned usingWire;
struct Serial {
    bool locked=false;
    Serial(){
        for(unsigned retry=0;retry<100 && !locked;++retry){
            unsigned free=0;
            locked=__atomic_compare_exchange_n(&usingWire,&free,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
            if(!locked)IOSleep(1);
        }
    }
    ~Serial(){if(locked)__atomic_store_n(&usingWire,0u,__ATOMIC_RELEASE);}
};
}
// Serialized between the USB role and display link workers. Firmware
// normally leaves DPDM open. A busy serial engine keeps that existing path.
extern "C" int hes_usb_dpdm(bool host){
    Serial guard;
    if(!guard.locked)return -2;
    if(!WcdWire::retire() || aux.pending()){
        history[!host].save({SwitchTrace::Ownership,1});return -2;
    }
    if(!host && !path.pending())return 0;
    WcdWire wire;
    bool ok=wire.init() && path.apply(wire,host);
    if(!wire.report(!host,ok,path.reason,path.faultReg))return -2;
    if(!ok){
        if(path.pending())return -2;
        return path.otherMux?-3:-1;
    }
    return 0;
}

extern "C" int hes_dp_aux_switch(bool on,bool reverse){
    Serial guard;
    if(!guard.locked)return -2;
    if(!WcdWire::retire() || path.restorePage){
        history[2+!on].save({SwitchTrace::Ownership,2});return -2;
    }
    if(!on && !aux.pending())return 0;
    // Reopen if an I2C error invalidated the FIFO state during rollback.
    for(unsigned i=0;i<2;i++){
        WcdWire wire;
        const bool ok=wire.init() && aux.apply(wire,on && !i,reverse);
        if(!wire.report(on && !i?2:3,ok,aux.reason,aux.faultReg))return -2;
        if(ok)return i && on?-1:0;
        if(!aux.pending())return -1;
    }
    return -2;
}

// Called by the same serialized USB worker as both role transitions.
extern "C" void hes_wcd_history(){
    for(unsigned i=0;i<4;i++)history[i].report(i);
}
