// Replay the production shared SE3 lease against a disconnected register model.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <map>
#include "GeniI2c.h"
static std::map<uintptr_t,unsigned> data;
static unsigned writes,delay;
static uintptr_t rejected;
static void IOSleep(unsigned ms){delay+=ms*1000;}
static void IODelay(unsigned us){delay+=us;}
namespace hes {
struct IoWindow {
    uintptr_t base=0;
    bool map(uintptr_t b,unsigned=4096){assert(!base);base=b;return b!=rejected;}
    unsigned read(unsigned off)const{assert(base);return data[base+off];}
    void write(unsigned off,unsigned v){assert(base);data[base+off]=v;++writes;}
    bool update(unsigned off,unsigned mask,unsigned bits){
        write(off,(read(off)&~mask)|(bits&mask));return true;
    }
};
struct GeniWire {
    IoWindow regs;
    bool idle()const{return !(regs.read(GENI_STATUS)&1);}
    bool prepare(unsigned a,unsigned khz){
        assert(a==14 && khz==400);regs.write(GENI_CLK_CFG,33);return true;
    }
    bool read(unsigned,unsigned,uint8_t *,unsigned){assert(false);return false;}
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
    puts("HES WCD shared clock, late SE3, missing map, changed pin and ownership recovery OK");
}
