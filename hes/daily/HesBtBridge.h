// Hamilton H4 bridge. Commands may span several tty writes. Stream large
// non-command bodies immediately and never reinterpret their payload bytes.
#pragma once
#include <stdint.h>
#include <string.h>
namespace hes {
struct BtBatch {
    static constexpr unsigned limit=1024, maxCommand=4+255;
    uint8_t bytes[limit+maxCommand];
    uint8_t command[maxCommand],header[4];
    unsigned length,held,type,need,got,left,session;
    void reset(unsigned epoch){
        session=epoch;
        length=held=type=need=got=left=0;
    }
    template<class Rewrite>
    bool feed(unsigned epoch,const uint8_t *data,unsigned n,Rewrite rewrite){
        if(n>limit || (n && !data))return false;
        if(epoch!=session)reset(epoch);
        // At most one previously incomplete command can be emitted in
        // addition to this read. No allocations in the serial worker.
        length=0;
        while(n){
            if(left){
                const unsigned take=n<left?n:left;
                memcpy(bytes+length,data,take);
                data+=take;n-=take;left-=take;length+=take;
            }else if(need){
                const uint8_t v=*data++;--n;
                bytes[length++]=header[got++]=v;
                if(got==need){
                    if(type==4)left=header[1];
                    else if(type==3)left=header[2];
                    else left=header[2]|(unsigned(header[3]&(type==5?63:255))<<8);
                    need=got=0;
                }
            }else if(held || *data==1){
                command[held++]=*data++;--n;
                if(held>=4 && held==4u+command[3]){
                    rewrite(command,held);
                    memcpy(bytes+length,command,held);
                    length+=held;
                    held=0;
                }
            }else{
                type=bytes[length++]=*data++;--n;
                if(type==2 || type==5)need=4;
                else if(type==3)need=3;
                else if(type==4)need=2;
            }
        }
        return true;
    }
};
inline unsigned btIdleMs(bool irq,bool open,bool recent,bool dark){
    // An active tty may have outstanding BLE work. The top IRQ and tty
    // callbacks still wake the worker immediately, even with the screen off.
    if(recent)return irq?10:1;
    if(open)return irq?50:1;
    if(!irq)return dark?10:5;
    return dark?1000:250;
}
}
