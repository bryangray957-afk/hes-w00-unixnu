// Replay the production shared SE3 lease against a disconnected register model.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include "GeniI2c.h"
static std::map<uintptr_t,unsigned> data;
static unsigned writes,delay,selectedDiv,lineMask;
static std::vector<std::string> records;
extern "C" void hes_record(const char *s){records.emplace_back(s);}
static unsigned requests;
static uintptr_t rejected;
static unsigned failPad,accesses;
static bool accepted;
static void IOSleep(unsigned ms){delay+=ms*1000;}
static void IODelay(unsigned us){delay+=us;}
namespace hes {
struct IoWindow {
    uintptr_t base=0;
    bool map(uintptr_t b,unsigned=4096){assert(!base);base=b;return b!=rejected;}
    unsigned read(unsigned off)const{
        assert(base);
        if(off==4 && (base==0xf12c000 || base==0xf12d000) &&
           (lineMask&(base==0xf12c000?1:2)) && (data[base]&0x2003)==0x2003)
            return data[base+off]|1u;
        return data[base+off];
    }
    void write(unsigned off,unsigned v){assert(base);data[base+off]=v;++writes;}
    bool update(unsigned off,unsigned mask,unsigned bits){
        bool fault=false;
        if(base==0xf12c000 || base==0xf12d000)fault=++accesses==failPad;
        if(!fault || accepted)write(off,(data[base+off]&~mask)|(bits&mask));
        return !fault;
    }
};
struct GeniWire {
    IoWindow regs;
    bool idle()const{return !(regs.read(GENI_STATUS)&1);}
    bool prepare(unsigned a,unsigned khz,unsigned div=0){
        selectedDiv=div;
        assert(a==14 && khz==400);regs.write(GENI_CLK_CFG,33);return true;
    }
    bool read(unsigned a,unsigned,uint8_t *,unsigned){assert(a==14);++requests;return false;}
    bool write(unsigned,unsigned,const uint8_t *,unsigned){assert(false);return false;}
};
static bool hes_gcc_update(uintptr_t base,unsigned off,unsigned mask,unsigned bits,unsigned *added){
    assert(base==0x152000 && off==8);
    if(added)*added|=bits&~data[base+off];
    IoWindow w{base};
    return w.update(off,mask,bits);
}
}
#include "wcd-wire.inc"
int main(){
    constexpr uintptr_t gcc=0x152008,port=0xa8c000,sda=0xf12c000,scl=0xf12d000;
    constexpr unsigned preexisting=1u<<18,other=1u<<7;
    data[gcc]=preexisting;
    data[port+GENI_FW_REVISION]=GENI_PROTO_I2C<<8;
    data[port+GENI_CLK_CFG]=0x42;
    data[sda+4]=data[scl+4]=1;
    data[port+GENI_STATUS]=1u<<12;
    { WcdWire w;assert(!w.init() && w.finish() && !delayed.pending()); }
    assert(data[gcc]==preexisting);
    data[port+GENI_STATUS]=0;
    {
        WcdWire w;assert(w.init());
        data[gcc]|=other;
        data[port+GENI_STATUS]=1;
        const unsigned before=writes;
        assert(!w.finish() && delayed.pending() && writes==before);
    }
    const unsigned before=writes;
    data[port+GENI_STATUS]=1u<<12;
    assert(!WcdWire::retire() && writes==before);
    data[port+GENI_STATUS]=0;
    rejected=port;
    assert(!WcdWire::retire() && writes==before);
    rejected=0;
    const auto owned=data[scl];
    data[scl]=0x3207;
    assert(!WcdWire::retire() && writes==before);
    data[scl]=owned;
    assert(WcdWire::retire() && !delayed.pending());
    assert(data[gcc]==(preexisting|other) && !data[sda] && !data[scl]);
    assert(data[port+GENI_CLK_CFG]==0x42);
    assert(WcdWire::retire() && delay>=200);
    constexpr auto cfg=0x1182a4u;
    // Sleep inputs rise only after applying the .117 active pull. A
    // grounded line must not see any address or clock transaction.
    data[sda+4]=data[scl+4]=0;
    for(lineMask=0;lineMask<4;lineMask++){
        WcdWire w;
        assert(w.init()==(lineMask==3));
        assert(lineMask==3 || w.trace.step==SwitchTrace::Lines);
        assert(!requests && w.finish() && !delayed.pending() && !data[sda] && !data[scl]);
    }
    lineMask=3;
    // For both pins inject a write refusal and a lost readback after
    // the hardware took the change. Neither leaves votes or bias behind.
    for(bool gpio:{false,true})for(bool reached:{false,true}){
        data[port+GENI_FW_REVISION]=gpio?0:GENI_PROTO_I2C<<8;
        for(failPad=1;failPad<=(gpio?6u:4u);failPad++){
            accesses=0;accepted=reached;
            WcdWire w;assert(!w.init() && w.trace.step==SwitchTrace::Pull);
            assert(w.finish() && !delayed.pending());
            assert(!data[sda] && !data[scl] && !(data[sda+4]&2) && !(data[scl+4]&2));
            assert(data[gcc]==(preexisting|other));
        }
    }
    failPad=0;
    data[port+GENI_FW_REVISION]=GENI_PROTO_I2C<<8;
    for(unsigned v:{0u,1u,0x609u,0x607u,0x111u,0x10bu,0x2601u,0x301u}){
        data[cfg]=v;data[cfg+4]=8;data[cfg+8]=~17u;
        WcdWire w;
        assert(w.init()==(v!=0x301));
        if(v==0x301)assert(w.trace.step==SwitchTrace::Source);
        else{
            assert(selectedDiv==(v<=1?0:v==0x607?8:v==0x10b?11:v==0x2601?10:7));
            if(v==0x2601){
                data[cfg+8]^=1;
                assert(!w.finish() && delayed.pending());
                data[cfg+8]^=1;
                assert(WcdWire::retire());continue;
            }
        }
        assert(w.finish() && data[gcc]==(preexisting|other));
    }
    data[cfg]=1;
    for(unsigned off:{GENI_STATUS,GENI_DMA_MODE,GENI_TX_FIFO_STATUS,GENI_RX_FIFO_STATUS,0xe18u,GENI_M_IRQ_STATUS}){
        data[port+off]=1;
        assert(hes_dp_aux_switch(true,false)==-1 && !requests && !aux.pending());
        assert(history[2].sample.step==SwitchTrace::Busy);
        data[port+off]=0;
    }
    // An I2C address failure is not a sink timeout. Retain it on replug.
    assert(hes_dp_aux_switch(true,false)==-1 && requests==1 && history[2].count==7);
    assert(hes_usb_dpdm(true)==-1 && requests==2 && !delayed.pending());
    assert(!hes_dp_aux_switch(false,false) && !hes_usb_dpdm(false));
    hes_wcd_history();hes_wcd_history();hes_wcd_history();
    assert(records.size()==4 && records[0]==records[2] && records[1]==records[3]);
    assert(records[0].find("WCDPATH 0 1 12 2 1 3 ")!=std::string::npos &&
           records[1].find("WCDPATH 2 7 12 2 1 3 ")!=std::string::npos);
    assert(hes_dp_aux_switch(true,true)==-1 && history[2].count==1);
    assert(!data[sda] && !data[scl] && !data[sda+4] && !data[scl+4]);
    puts("HES WCD sleep bias, held lines, clock families, DMA/GSI/IRQ, late RCG and retained report OK");
    puts("HES WCD shared clock, late SE3, missing map, changed pin and ownership recovery OK");
}
