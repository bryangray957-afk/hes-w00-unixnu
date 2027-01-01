#include "HesTraffic.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
enum {NW_CSUM_RX_VALID=1,MBUF_CSUM_DID_IP=1,MBUF_CSUM_IP_GOOD=2,
      MBUF_CSUM_DID_DATA=4,MBUF_CSUM_PSEUDO_HDR=8};
using mbuf_t=unsigned*;
static bool gHwCsum=true;
static void mbuf_set_csum_performed(mbuf_t m,unsigned value,unsigned sum){
    assert(sum==((value&4)?65535u:0u));*m=value;
}
#include "wifi-rx.inc"

int main(){
    HesTraffic t;
    assert(!t.update(true,1000,1000,1000));
    assert(t.update(true,2000,12501000,1251000) && t.down==100000 && t.up==10000);
    assert(t.update(true,3250,12501000,1407250) && !t.down && t.up==1000);
    assert(!t.update(true,3250,99,99) && !t.down && !t.up);
    assert(!t.update(true,3300,10,10) && !t.down);
    assert(!t.update(true,9500,1000,2000));
    assert(!t.update(false,9600,0,0));
    assert(!t.update(true,10000,UINT32_MAX,UINT32_MAX));
    assert(t.update(true,11000,UINT32_MAX+125000ULL,UINT32_MAX+62500ULL));
    assert(t.down==1000 && t.up==500);
    assert(!HesTraffic::kbps(UINT64_MAX,1));
    unsigned mask=0;
    uint8_t frame[80]={};
    auto apply=[&](unsigned expected,unsigned held=80,unsigned flags=1){
        mask=0;
        apply_rx_csum(&mask,frame,held,sizeof frame,flags);
        assert(mask==expected);
    };
    frame[12]=8;frame[14]=0x45;frame[17]=60;frame[23]=6;
    apply(15);apply(0,80,0);apply(0,33);
    frame[20]=0x20;apply(0);frame[20]=0;
    frame[17]=90;apply(0);frame[17]=60;
    frame[23]=17;apply(3);frame[41]=1;apply(15);apply(3,41);
    frame[14]=0x46;apply(0);
    memset(frame,0,sizeof frame);
    frame[12]=0x86;frame[13]=0xdd;frame[14]=0x60;frame[19]=24;frame[20]=6;
    apply(12);apply(0,61);
    frame[20]=17;apply(0);frame[61]=1;apply(12);
    frame[20]=44;apply(0);
    frame[20]=6;gHwCsum=false;apply(0);
    puts("HES en0 RX checksum, fragments, short packets, resets and data rates OK");
}
