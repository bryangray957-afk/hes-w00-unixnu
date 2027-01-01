// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "UpstreamHesFan.h"
#include "HesFanHwProto.h"

// Reuse the pinned Honor GPIO and LPG transactions through our bounded
// transport. No lamp access, direct MMIO, retry or extra worker is added.
class HesUpstreamFanPort {
    const hes_fan_hw_io &io;
    uint8_t subs[HES_FAN_HW_BLOCKS]{};
    static bool block(hes::chassis::Line line, hes_fan_hw_block &out) {
        using namespace hes::chassis;
        switch(line){
            case Power:out=HES_FAN_HW_POWER_GPIO;return true;
            case Signal:out=HES_FAN_HW_PWM_GPIO;return true;
            case Tach:out=HES_FAN_HW_FG_GPIO;return true;
            case Lpg:out=HES_FAN_HW_PWM;return true;
            default:return false;
        }
    }
public:
    explicit HesUpstreamFanPort(const hes_fan_hw_io &transport):io(transport){}
    bool identify(hes::chassis::Line line){
        hes_fan_hw_block b;uint32_t owner=~0u;uint8_t type=0,sub=0;
        if(!block(line,b) || io.owner(io.ctx,b,&owner) || owner ||
           io.read8(io.ctx,b,4,&type) || io.read8(io.ctx,b,5,&sub) ||
           !hes::chassis::identity(line,type,sub))return false;
        // This adapter is intentionally limited to our observed hardware.
        const uint8_t expected[]={0x0b,0x13,0x15,0x12};
        if(sub!=expected[b])return false;
        subs[b]=sub;return true;
    }
    unsigned subtype(hes::chassis::Line line)const{
        hes_fan_hw_block b;return block(line,b)?subs[b]:0;
    }
    bool mayRetry(hes::chassis::Line)const{return false;}
    bool read(hes::chassis::Line line,unsigned reg,uint8_t &value){
        hes_fan_hw_block b;return block(line,b) && !io.read8(io.ctx,b,uint8_t(reg),&value);
    }
    bool write(hes::chassis::Line line,unsigned reg,uint8_t value){
        hes_fan_hw_block b;return block(line,b) && hes::chassis::writable(line,reg) &&
            !io.write8(io.ctx,b,uint8_t(reg),value);
    }
    bool pair(unsigned value){return value<=63 && !io.write16le(io.ctx,HES_FAN_HW_PWM,0x44,uint16_t(value));}
    bool entryReady(){
        using namespace hes::chassis;
        for(unsigned i=Power;i<Count;++i)if(!identify(Line(i)))return false;
        uint8_t ctrl=0;
        if(!read(Lpg,0x46,ctrl) || (ctrl&0x80))return false;
        const Line outputs[]={Power,Signal};
        for(Line line:outputs){
            uint8_t analog=0;
            if(!read(line,0x4a,analog) || analog)return false;
        }
        // A previously captured MagicOS handoff leaves Power in mode 2
        // with output low. Recognize the complete snapshot honestly; the
        // upstream gpio() below then changes it to the reference mode 1.
        uint8_t cfg[7]{};
        for(unsigned i=0;i<7;++i)if(!read(Power,0x40+i,cfg[i]))return false;
        if(cfg[0]==2){
            const uint8_t handoff[]={2,0,4,0,0,1,0x80};
            for(unsigned i=0;i<7;++i)if(cfg[i]!=handoff[i])return false;
            // Validate the remaining two pins with the same upstream rules.
            const Line inputs[]={Signal,Tach};
            for(Line line:inputs){
                uint8_t en=0,mode=0,src=0;
                if(!read(line,0x46,en)||!read(line,0x40,mode)||!read(line,0x44,src))return false;
                if(!(en&128))continue;
                if(line==Tach){if(!tachInput(subtype(Tach),mode,src))return false;}
                else if((mode&3)>1 || ((src&15) && (src&15)!=2))return false;
            }
            return true;
        }
        Fan probe;return probe.idle(*this);
    }
    bool start(unsigned pct,hes::chassis::Check &check){
        using namespace hes::chassis;
        return gpio(*this,Power,&check) && gpio(*this,Tach,&check) &&
            gpio(*this,Signal,&check) && pulse(*this,pct,&check) &&
            set(*this,Signal,0x44,0x82,0x8f,&check) &&
            set(*this,Power,0x44,0x80,0x8f,&check);
    }
};
