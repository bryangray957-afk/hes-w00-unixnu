// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "HesHonorMmio.h"
#include "HesHonorUsbTuning.h"
#include <cassert>
#include <cstring>
#include <cstdio>
int main(){
    uint32_t words[4]={1,2,3,4};
    heshonor::Page<true> p(words,4);
    p[0]=p[1];assert(words[0]==2);
    p[1]|=4;assert(words[1]==6);
    p[1]&=2;assert(words[1]==2);
    p[4]=9;assert(uint32_t(p[4])==~0u && words[3]==4);
    heshonor::Page<false> input=p;assert(input[0]==2 && input==p);
    assert(!(p+4) && (p+2)[0]==3);
    uint8_t bytes[HES_HONOR_QMP_BYTES]={'H','E','S','Q','M','P','0','1'};
    for(unsigned i=0;i<166;++i){const unsigned off=0x1000+4*i;
        bytes[8+4*i]=off&255;bytes[9+4*i]=off>>8;bytes[10+4*i]=i;}
    unsigned short out[166][2]{};
    assert(hes_honor_qmp_decode(bytes,sizeof(bytes),out));
    unsigned short previous[166][2];memcpy(previous,out,sizeof(out));
    assert(!hes_honor_qmp_decode(bytes,sizeof(bytes)-1,out));
    for(unsigned i=0;i<166;++i){
        bytes[11+4*i]=1;assert(!hes_honor_qmp_decode(bytes,sizeof(bytes),out));bytes[11+4*i]=0;
        bytes[8+4*i]|=1;assert(!hes_honor_qmp_decode(bytes,sizeof(bytes),out));bytes[8+4*i]&=~1u;
        assert(!memcmp(out,previous,sizeof(out)));
    }
    bytes[0]=0;assert(!hes_honor_qmp_decode(bytes,sizeof(bytes),out));
    puts("Honor USB: bounded MMIO and private QMP table validation passed");
}
