// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "HesGeniWire.h"
#include "HesWcdSwitch.h"
#include "HesWcdAux.h"
#include "HesWcdPins.h"
namespace {
using namespace hes;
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
    unsigned outputs[2]{};
    bool pending() const {return borrowed || granted || claimed;}
};
static WcdLease delayed;
struct WcdWire : GeniWire, WcdLease {
    IoWindow gcc{},ahb{},se{},pins[2]{};
    static void pause(unsigned us){
        if(us>=1000)IOSleep((us+999)/1000);
        else IODelay(us);
    }
    bool quiet()const{
        // Refuse an active owner, FIFO contents, DMA/GSI or pending IRQ.
        return !(regs.read(GENI_STATUS)&0x1003) && !(regs.read(GENI_DMA_MODE)&1) &&
               !GENI_TX_FIFO_WORDS(regs.read(GENI_TX_FIFO_STATUS)) &&
               !GENI_RX_FIFO_WORDS(regs.read(GENI_RX_FIFO_STATUS)) &&
               !(regs.read(0xe18)&15) && !regs.read(GENI_M_IRQ_STATUS);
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
        if(!connect() || !hes_gcc_update(gcc.base,8,votes,votes,&granted))return false;
        bool on=false;
        for(unsigned i=0;i<100 && !on;i++){
            on=clocks();
            if(!on)IODelay(10);
        }
        // SE3 is marked shared. Never reclaim another GSI or active FIFO.
        if(!on || (se.read(0x2a0)&1) || (se.read(0x2a4)&0x371e) ||
           !quiet())return false;
        unsigned rev=regs.read(GENI_FW_REVISION),disable=regs.read(GENI_IF_DISABLE);
        if(rev==~0u || disable==~0u)return false;
        const unsigned protocol=(rev>>8)&255;
        if(protocol && protocol!=GENI_PROTO_I2C)return false;
        software=protocol==0 || (disable&1);
        for(unsigned i=0;i<2;i++){
            pads[i]=pins[i].read(0);
            const unsigned fn=(pads[i]>>2)&15;
            outputs[i]=pins[i].read(4);
            if(outputs[i]==~0u || fn>1 || (!fn && (pads[i]&0x200)) ||
               ((pads[i]&0x1800)==0x800) || !(outputs[i]&1))return false;
        }
        IODelay(10);
        if(!quiet() || !sample(true) || !sample(false))return false;
        for(unsigned i=0;i<2;i++){
            ++claimed;
            if(software && !pins[i].update(4,2,0))return false;
            if(!pins[i].update(0,mask,software?0x2003:0x2007))return false;
        }
        if(software){IODelay(10);return free();}
        unsigned n=0;
        for(unsigned off:offsets){
            const unsigned x=regs.read(off);
            if(x==~0u)return false;
            original[n++]=x;
        }
        if(!idle())return false;
        borrowed=true;
        return prepare(address,400);
    }
    bool get(uint8_t off,uint8_t &v){
        return software?hesusb::WcdPins<WcdWire>{*this}.transfer(off,v,true):read(address,off,&v,1);
    }
    bool put(uint8_t off,uint8_t v){
        return software?hesusb::WcdPins<WcdWire>{*this}.transfer(off,v,false):write(address,off,&v,1);
    }
    bool restore(){
        if((claimed || borrowed) && !clocks())return false;
        for(unsigned i=0;i<claimed;i++){
            const unsigned now=pins[i].read(0);
            const unsigned owned=software?mask&~0x200u:mask;
            if(now==~0u || ((now&mask)!=(pads[i]&mask) &&
               (now&owned)!=(software?0x2003u:0x2007u)))return false;
        }
        if(borrowed){
            // wait() already issued CANCEL/ABORT on transfer failure.
            // A late retire must not release another user's clock or pins.
            if((se.read(0x2a0)&1) || (se.read(0x2a4)&0x371e))return false;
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
            if(software && !pins[i].update(4,2,outputs[i]))return false;
            --claimed;
        }
        if(granted && !hes_gcc_update(gcc.base,8,granted,0,nullptr))return false;
        granted=0;
        return true;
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
    if(!guard.locked || !WcdWire::retire() || aux.pending())return -2;
    if(!host && !path.pending())return 0;
    WcdWire wire;
    bool ok=wire.init() && path.apply(wire,host);
    if(!wire.finish())return -2;
    if(!ok){
        if(path.pending())return -2;
        return path.otherMux?-3:-1;
    }
    return 0;
}

extern "C" int hes_dp_aux_switch(bool on,bool reverse){
    Serial guard;
    if(!guard.locked || !WcdWire::retire() || path.pageDirty)return -2;
    if(!on && !aux.pending())return 0;
    // Reopen if an I2C error invalidated the FIFO state during rollback.
    for(unsigned i=0;i<2;i++){
        WcdWire wire;
        const bool ok=wire.init() && aux.apply(wire,on && !i,reverse);
        if(!wire.finish())return -2;
        if(ok)return i && on?-1:0;
        if(!aux.pending())return -1;
    }
    return -2;
}
