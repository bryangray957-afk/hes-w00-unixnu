#pragma once
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <libkern/c++/OSSharedPtr.h>
#include <kern/clock.h>
#include <string.h>
extern "C" {
#include "GeniI2c.h"
bool hes_gcc_update(uintptr_t,unsigned,unsigned,unsigned,unsigned *);
}
namespace hes {
// Keep the entire MMIO descriptor on logical page boundaries in both VM
// profiles. Never use a physical translation-page number as a VM ppnum.
struct IoWindow {
    OSSharedPtr<IOMemoryMap> keep;
    uintptr_t base=0;
    bool map(uint64_t pa,unsigned bytes=4096){
        const unsigned offset=unsigned(pa&0x3fff);
        if(!pa || !bytes || bytes>0x4000-offset || base)return false;
        IODeviceMemory *d=IODeviceMemory::withRange(pa-offset,0x4000);
        if(!d)return false;
        keep=OSSharedPtr<IOMemoryMap>(d->map(kIOMapAnywhere|kIOMapInhibitCache),OSNoRetain);
        d->release();
        if(!keep || !keep->getVirtualAddress())return false;
        base=uintptr_t(keep->getVirtualAddress())+offset;
        return true;
    }
    uint32_t read(unsigned off)const{return *reinterpret_cast<volatile uint32_t *>(base+off);}
    void write(unsigned off,uint32_t value){
        *reinterpret_cast<volatile uint32_t *>(base+off)=value;
        __asm__ volatile("dsb sy" ::: "memory");
    }
    bool update(unsigned off,uint32_t mask,uint32_t bits){
        uint32_t old=read(off);
        if(old==~0u)return false;
        if((old^bits)&mask)write(off,(old&~mask)|(bits&mask));
        return ((read(off)^bits)&mask)==0;
    }
};
inline uint64_t wireTimeUs(){
    uint64_t ns=0;
    absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
    return ns/1000;
}
struct GeniWire {
    IoWindow regs{};
    GeniI2c wire{};
    bool ready=false;
    static uint32_t read32(void *ctx,uint32_t off){return static_cast<IoWindow *>(ctx)->read(off);}
    static void write32(void *ctx,uint32_t off,uint32_t v){static_cast<IoWindow *>(ctx)->write(off,v);}
    static void delay(unsigned us){IODelay(us);}
    bool idle()const{
        return regs.base && ((regs.read(GENI_FW_REVISION)>>8)&255u)==GENI_PROTO_I2C &&
            !(regs.read(GENI_IF_DISABLE)&1u) && !(regs.read(GENI_STATUS)&GENI_M_CMD_ACTIVE) &&
            !GENI_TX_FIFO_WORDS(regs.read(GENI_TX_FIFO_STATUS)) &&
            !GENI_RX_FIFO_WORDS(regs.read(GENI_RX_FIFO_STATUS));
    }
    bool prepare(uint8_t address,unsigned khz,unsigned localDiv=0){
        ready=false;
        if(!idle() || (khz!=400 && khz!=1000) || (localDiv && (khz!=400 || localDiv>11)))return false;
        // Non-hub GENI, 19.2 MHz XO. .117 geni_i2c_clk_map.
        uint32_t div=localDiv?((localDiv<<4)|1u):(khz==1000?0x11u:0x21u);
        uint32_t counters=khz==1000?((2u<<20)|(8u<<10)|18u):((5u<<20)|(11u<<10)|22u);
        regs.write(GENI_CLK_CFG,div);
        regs.write(GENI_SCL_COUNTERS,counters);
        if(regs.read(GENI_CLK_CFG)!=div || regs.read(GENI_SCL_COUNTERS)!=counters)return false;
        const GeniIo io={read32,write32,&regs};
        ready=geni_i2c_prepare(&wire,&io,address,nullptr)==0;
        return ready;
    }
    bool wait(){
        // No IRQ consumer on these dedicated ports. Bound both the normal
        // transfer and cancellation. Never leave a stack buffer pending.
        int result=GeniPending;
        for(unsigned step=0;step<3 && result==GeniPending;step++){
            const uint64_t start=wireTimeUs();
            for(unsigned i=0;i<500 && wireTimeUs()-start<4000;i++){
                result=geni_i2c_poll(&wire);
                if(result!=GeniPending)break;
                IODelay(8);
            }
            if(result==GeniPending)result=geni_i2c_timeout(&wire);
        }
        if(result!=GeniDone){
            geni_i2c_recover(&wire,delay);
            ready=false;
        }
        return result==GeniDone;
    }
    bool transfer(uint8_t addr,const uint8_t *prefix,unsigned plen,uint8_t *data,unsigned len){
        if(!ready || !addr || addr>=128 || !prefix || !plen || plen>8 ||
           !data || !len || len>64 || geni_i2c_busy(&wire))return false;
        wire.address=addr;
        return !geni_i2c_start_read_buffer(&wire,prefix,plen,data,len) && wait();
    }
    bool read(uint8_t addr,uint8_t reg,uint8_t *data,unsigned len){
        return transfer(addr,&reg,1,data,len);
    }
    bool write(uint8_t addr,uint8_t reg,const uint8_t *data,unsigned len){
        if(!ready || !addr || addr>=128 || !data || !len || len>32 || geni_i2c_busy(&wire))return false;
        wire.address=addr;
        uint8_t buf[33]={reg};
        memcpy(buf+1,data,len);
        return !geni_i2c_start_write_buffer(&wire,buf,len+1) && wait();
    }
};
}
