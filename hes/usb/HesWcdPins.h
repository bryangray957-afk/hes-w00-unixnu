// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
namespace hesusb {
// GPIO 44/45 fallback after Iceland's WCD939x transport. Used only when
// the shared SE is idle but not in I2C FIFO mode. Never pulse a stuck bus,
// drive high, take over GSI, or send traffic to any address except 0x0e.
template<class Pin> struct WcdPins {
    Pin &pin;
    bool lost=false;
    bool set(bool clock,bool release){
        bool ok=pin.pull(clock,!release);
        if(!ok)lost=true;
        return ok;
    }
    bool high(){
        if(!set(true,true))return false;
        for(unsigned i=0;i<50;++i){
            if(pin.sample(true))return true;
            pin.pause(3);
        }
        lost=true;return false;
    }
    bool begin(){
        if(!set(false,true) || !high())return false;
        pin.pause(5);
        if(!pin.sample(false)){lost=true;return false;}
        if(!set(false,false))return false;
        pin.pause(5);
        return set(true,false);
    }
    bool bit(bool value,bool *sample=nullptr){
        if(!set(false,value))return false;
        pin.pause(5);
        if(!high())return false;
        pin.pause(5);
        const bool data=pin.sample(false);
        if(sample)*sample=data;
        else if(value!=data){lost=true;return false;}
        if(!set(true,false))return false;
        pin.pause(2);return true;
    }
    bool send(uint8_t byte){
        for(unsigned n=8;n;--n)if(!bit((byte>>(n-1))&1))return false;
        bool nack=true;
        return bit(true,&nack) && !nack;
    }
    bool receive(uint8_t &byte){
        byte=0;
        for(unsigned n=0;n<8;n++){
            bool v=false;
            if(!bit(true,&v))return false;
            byte=uint8_t((byte<<1)|unsigned(v));
        }
        return bit(true); // one-byte NACK
    }
    bool end(){
        if(!lost && set(false,false)){
            pin.pause(5);
            if(high()){
                pin.pause(5);
                if(set(false,true)){
                    pin.pause(5);
                    return pin.sample(true) && pin.sample(false);
                }
            }
        }
        // Release without generating a STOP if arbitration was lost.
        (void)set(false,true);(void)set(true,true);return false;
    }
    bool transfer(uint8_t reg,uint8_t &v,bool read){
        if(!pin.free())return false;
        const bool ok=begin() && send(0x1c) && send(reg) &&
            (read?(begin() && send(0x1d) && receive(v)):send(v));
        return end() && ok;
    }
};
}
