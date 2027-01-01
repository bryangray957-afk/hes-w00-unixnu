#pragma once
#include <stdint.h>
#include <string.h>

namespace hes {
struct Network {
    uint8_t magic[4],length,ssid[32];
    char key[64];
    bool valid() const {
        if(memcmp(magic,"HES1",4) || !length || length>sizeof ssid)return false;
        for(unsigned i=0;i<sizeof ssid;++i){
            uint8_t c=ssid[i];
            if(i<length?(!c || c=='\r' || c=='\n'):c!=0)return false;
        }
        for(char c:key)if(!(c>='0' && c<='9') && !(c>='a' && c<='f'))return false;
        return true;
    }
    template<class Bss> bool matches(const Bss &b) const {
        // Only a visible, protected AP with the exact byte string. Never
        // fall back to an open network with the same name.
        return length && length<=sizeof ssid && b.ssid_len==length &&
               (b.caps&0x10u)!=0 && !memcmp(b.ssid,ssid,length);
    }
    void clear(){
        auto *p=reinterpret_cast<volatile uint8_t *>(this);
        for(unsigned i=0;i<sizeof *this;i++)p[i]=0;
    }
};
static_assert(sizeof(Network)==101,"HES WPA2 profile");
inline bool sameNetwork(const Network &a,const Network &b){
    return a.length && a.length<=sizeof a.ssid && a.length==b.length &&
           !memcmp(a.ssid,b.ssid,a.length);
}
template<class Read>
void mergeSaved(Network (&profiles)[2],unsigned &available,Read read){
    Network staged{};
    if(read(reinterpret_cast<uint8_t *>(&staged),sizeof staged) && staged.valid()){
        // Slot 1 wins ties. If it replaces slot 0, first move the
        // independent backup out of the way instead of discarding it.
        if((available&1) && sameNetwork(profiles[0],staged)){
            if((available&2) && !sameNetwork(profiles[1],staged))profiles[0]=profiles[1];
            else available&=~1u;
        }else if(available==2 && !sameNetwork(profiles[1],staged)){
            profiles[0]=profiles[1];available|=1;
        }
        profiles[1]=staged;available|=2;
    }
    staged.clear();
}
// The network daemon cleans up associations which it did not request.
// Limit Sheng's keep-join behaviour to one clean-up burst on the first
// automatic link. The first daemon interaction may be minutes after boot.
// Power and explicit network changes always bypass this test.
struct BootLink {
    uint64_t first=0,ignored=0;
    // An explicit leave stops recovery for this radio session. A later
    // user OFF -> ON can resume the previous boot profile, unless a new
    // network was requested meanwhile. Repeated ON never resumes it.
    bool managed=false;
    void up(uint64_t now){
        __atomic_store_n(&managed,true,__ATOMIC_RELEASE);
        uint64_t empty=0;
        __atomic_compare_exchange_n(&first,&empty,now,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
    }
    void cancel(){__atomic_store_n(&first,~uint64_t(0),__ATOMIC_RELEASE);}
    void manual(){
        cancel();
        __atomic_store_n(&managed,false,__ATOMIC_RELEASE);
    }
    bool canRestore()const{return __atomic_load_n(&managed,__ATOMIC_ACQUIRE);}
    bool keep(uint64_t now,bool managed){
        uint64_t start=__atomic_load_n(&first,__ATOMIC_ACQUIRE);
        if(!managed || !start || now<start || !canRestore())return false;
        uint64_t prev=0;
        if(__atomic_compare_exchange_n(&ignored,&prev,now,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return true;
        // Disassociate and deauthenticate can be issued as a pair.
        return now>=prev && now-prev<500;
    }
};
// Only the existing 1 Hz traffic worker owns these counters. A successful
// managed join arms one recovery. A minute of stability restores the budget.
struct Recovery {
    unsigned idle=0,stable=0,cycles=0;
    bool poll(bool armed,bool up,bool free,bool cancelled,bool running){
        if(cancelled || !armed || running){idle=stable=0;return false;}
        if(up){
            idle=0;
            if(stable<60 && ++stable==60)cycles=0;
            return false;
        }
        stable=0;
        if(!free){idle=0;return false;}
        if(cycles>=3 || ++idle<(2u<<cycles))return false;
        ++cycles;idle=0;
        return true;
    }
};
}
