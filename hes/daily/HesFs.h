#pragma once
#include <stdint.h>
#include "HesFsTables.h"

namespace fs19 {
// qupv3_hub_i2c4_sda_active/scl_active on .117 both request qcom,i2c_pull.
// pinctrl-kaanapali.c: GPIO72/73 function 1, drive 2 mA, pull-up + bit 13.
constexpr uint32_t wireMask=0x3ffu|(1u<<13);
inline bool configureWire(uint32_t old,uint32_t &config){
    if(old==~0u || ((old>>2)&15u)>1)return false;
    config=(old&~wireMask)|(1u<<13)|7u;
    return true;
}
constexpr uint8_t chips[]={0x51,0x50};
// Lowest level in HES prot-bsg-table / prot-csg-table. The graph further
// limits PCM amplitude. Do not attempt to duplicate Android's speaker boost.
constexpr uint16_t volume=0x3000+947*32;

template<class Bus> struct Pair {
    Bus &bus;
    bool present=false,playing=false;
    bool update(uint8_t chip,Reg op){
        uint16_t v=op.value;
        if(op.mask!=0xffff){
            uint16_t old=0;
            if(!bus.read(chip,op.id,old))return false;
            v=(old&~op.mask)|(v&op.mask);
        }
        if(op.id==0x16)v=volume;
        return bus.write(chip,op.id,v);
    }
    template<unsigned N> bool apply(uint8_t chip,const Reg (&list)[N]){
        for(const auto &op:list)if(!update(chip,op))return false;
        return true;
    }
    bool ready(){
        if(present)return true;
        for(uint8_t chip:chips){
            uint16_t id=0;
            if(!bus.read(chip,3,id) || id!=0x5500)return false;
        }
        present=true;
        return true;
    }
    bool init(){
#ifdef HES_PUBLIC_CI_NO_FS_TABLES
        return abort();
#endif
        if(!ready())return abort();
        for(uint8_t chip:chips){
            if(!bus.write(chip,0x10,3))return abort();
            if(!(chip==0x51?apply(chip,init1):apply(chip,init2)))return abort();
            if(!bus.write(chip,0x10,1) || !bus.write(chip,0x11,0x22))return abort();
            if(!(chip==0x51?apply(chip,music1):apply(chip,music2)))return abort();
            // fs19v4_hw_params: 48 kHz, 3.072 MHz, two 32-bit slots.
            if(!update(chip,{0x17,0x9000,0xf000}) || !bus.write(chip,0xa1,0x260) ||
               !bus.write(chip,0xa2,0x180) || !bus.write(chip,0xa3,0x0c) ||
               !bus.write(chip,0x16,volume))return abort();
            uint16_t readback=0;
            if(!bus.read(chip,0x17,readback) ||
               (readback&0xf018)!=(chip==0x51?0x9008:0x9010))return abort();
        }
        return true;
    }
    bool abort(){
        if(present)for(uint8_t chip:chips){
            bus.write(chip,0x10,1);
            bus.write(chip,0x11,0x22);
        }
        bus.reset(false);
        playing=present=false;
        return false;
    }
    bool start(){
        if(playing)return true;
        if(!present)return false;
        for(uint8_t chip:chips)if(!bus.write(chip,0x11,0xef))return abort();
        bus.delay(5);
        for(uint8_t chip:chips)if(!bus.write(chip,0x10,0))return abort();
        playing=true;
        return true;
    }
    bool check(){
        if(!playing)return false;
        for(uint8_t chip:chips){
            uint16_t latched=0,state=0,power=0;
            if(!bus.read(chip,0xab,latched) || !bus.read(chip,8,state) ||
               !bus.read(chip,5,power) || (latched&0x3d32) || state!=0x42 ||
               (power&15)!=15)return abort();
        }
        return true;
    }
    bool waitFor(uint8_t chip,uint8_t reg,uint16_t mask,bool set){
        for(unsigned poll=0;poll<20;poll++){
            uint16_t v=0;
            if(!bus.read(chip,reg,v))return false;
            if(bool(v&mask)==set)return true;
            bus.delay(2);
        }
        return false;
    }
    bool stop(){
        if(!playing)return true;
        for(uint8_t chip:chips)if(!bus.write(chip,0x10,1))return abort();
        bus.delay(5);
        for(uint8_t chip:chips)if(!waitFor(chip,0x4c,0x4000,true))return abort();
        bus.delay(5);
        for(uint8_t chip:chips)if(!waitFor(chip,6,2,false))return abort();
        for(uint8_t chip:chips)if(!bus.write(chip,0x11,0x22))return abort();
        playing=false;
        return true;
    }
};
// Guard small transducers without assuming the reference tablet's EQ.
// DC blocker (~175 Hz at 48 kHz), conservative headroom, no positive gain.
struct Filter {
    int32_t state[2]{};
    int16_t run(int16_t input,unsigned ch){
        const int32_t x=(int32_t)input*1024;
        state[ch]+=((x-state[ch])*23)/1024;
        const int32_t s=(x-state[ch])/4096;
        return s>8191?8191:s< -8191?-8191:(int16_t)s;
    }
};
}
