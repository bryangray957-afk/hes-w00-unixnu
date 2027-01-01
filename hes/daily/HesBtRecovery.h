// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
namespace hes {
// One UART owner for the lifetime of the tty. Only the owner reboots
// Hamilton. An interrupted transaction is never a retryable byte stream.
enum BtOwner : unsigned { Absent, Starting, Online, Offline, Blocked };
inline unsigned btRetryMs(unsigned stage,unsigned tries,bool safe,bool mismatch){
    if(!safe || mismatch)return 0;
    if(stage>=3 && stage<=6)return tries==0?100:tries==1?500:0;
    if(stage==7 || stage==9)return tries==0?350:0;
    return 0;
}
// GENI_STATUS M and S active bits. Never clear the clocks or the shared
// WCN power vote. The source must be quiescent before reprogramming SE5.
template<class Read,class Write,class Wait>
bool btQuiesce(Read read,Write write,Wait wait,bool includeRx=true){
    constexpr unsigned status=0x40,tx=1u,rx=1u<<12;
    const unsigned mask=includeRx?tx|rx:tx;
    for(unsigned pass=0;pass<2;++pass){
        const auto active=read(status);
        if(active==0xffffffffu)return false;
        if(!(active&mask))return true;
        // Ask the sequencer to cancel first. Abort only the direction
        // still active after the bounded grace period. Live TX never
        // interrupts the secondary RX sequencer.
        const unsigned control=pass?2u:4u;
        if(active&tx)write(0x604u,control);
        if(includeRx && (active&rx))write(0x634u,control);
        for(unsigned i=0;i<(pass?160u:40u);i++){
            const auto now=read(status);
            if(now==0xffffffffu)return false;
            if(!(now&mask))return true;
            wait(10);
        }
    }
    return !(read(status)&mask);
}
}
