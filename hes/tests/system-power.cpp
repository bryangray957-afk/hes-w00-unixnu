#include "HesSystemPower.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

int main(){
    using namespace hes::psci;
    for(const int version:{-1,0,1,2,3,0x10000,0x10001,0x10003,0x20000}){
        for(unsigned features=0;features<4;features++){
            unsigned calls=0;
            const Support supported=probe([&](uint32_t fn,uint32_t arg){
                if(!calls++){
                    assert(fn==0x84000000u && arg==0);
                    return version;
                }
                assert(version>=0x10000 && fn==0x8400000au && calls<=3);
                assert(arg==(calls==2?0x84000008u:0x84000009u));
                return features&(calls==2?1:2)?0:-1;
            });
            assert(calls==(version<0x10000?1:3));
            assert(supported.version==version);
            const unsigned expected=version<2?0u:version<0x10000?3u:features;
            assert(supported.mask==expected);
            for(unsigned type=0;type<256;type++){
                const auto fn=hes::psci::select(type,supported.mask);
                if((type==0 || type==3) && (expected&1))assert(fn==0x84000008u);
                else if(type==1 && (expected&2))assert(fn==0x84000009u);
                else assert(fn==0);
            }
            assert(!hes::psci::select(~0u,supported.mask));
        }
    }
    puts("HES PSCI version, partial support, halt/restart and panic exclusions OK");
}
