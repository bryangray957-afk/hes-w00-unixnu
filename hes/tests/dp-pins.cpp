// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "HesWcdPins.h"
#include <cassert>
#include <cstdio>
#include <vector>

struct Pins {
    bool level[2]={true,true};
    bool available=true;
    unsigned edges=0, pos=0,stretch=0,fail=0;
    std::vector<int> wire;
    bool free(){return available;}
    bool pull(bool clock,bool low){
        if(++edges==fail)return false;
        level[clock]=!low;return true;
    }
    bool sample(bool clock){
        if(clock && stretch){--stretch;return false;}
        if(clock)return level[clock];
        assert(level[1] && pos<wire.size());
        const int bit=wire[pos++];
        if(bit>=2){assert(level[0]);return bit==3;}
        assert(level[0]==bool(bit));
        return level[0];
    }
    void pause(unsigned us){assert(us>0);}
    void byte(unsigned n,bool receive=false){
        for(int i=7;i>=0;--i)wire.push_back((receive?2:0)+((n>>i)&1));
        wire.push_back(receive?1:2);
    }
    void start(){wire.push_back(1);}
    void stop(){wire.push_back(1);}
    void released(){assert(level[0] && level[1]);}
};

int main(){
    for(unsigned n=0;n<256;++n)for(bool read:{true,false}){
        Pins p;
        p.stretch=n%49;
        p.start();p.byte(0x1c);p.byte(0x81);
        if(read){p.start();p.byte(0x1d);}
        p.byte(n,read);p.stop();
        uint8_t data=read?0:n;
        assert(hesusb::WcdPins<Pins>{p}.transfer(0x81,data,read));
        assert(data==n && p.pos==p.wire.size());
        p.released();
    }
    Pins busy,timeout,arbitration,nack;
    uint8_t v=0xaf;
    busy.available=false;
    assert(!hesusb::WcdPins<Pins>{busy}.transfer(1,v,false) && busy.edges==0);
    timeout.stretch=50;
    assert(!hesusb::WcdPins<Pins>{timeout}.transfer(1,v,false));
    timeout.released();
    arbitration.wire={1,0,0,0,2};
    assert(!hesusb::WcdPins<Pins>{arbitration}.transfer(1,v,false));
    arbitration.released();
    nack.start();nack.byte(0x1c);nack.wire.back()=3;nack.stop();
    assert(!hesusb::WcdPins<Pins>{nack}.transfer(1,v,true));
    assert(v==0xaf);
    nack.released();
    puts("HES WCD AUX open-drain: 512 transfers, busy, stretching, timeout, arbitration, NACK");
}
