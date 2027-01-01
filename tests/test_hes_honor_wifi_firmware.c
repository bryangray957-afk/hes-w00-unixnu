/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesHonorWifiFirmware.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static const uint8_t blobs[3][8] = {{1},{2},{3}};
static unsigned calls, fault_at, fault;
static uint32_t selector;
static int get(const char *name, const uint8_t **data, uint32_t *bytes) {
    const char *names[] = {selector==2 ? "amss20.bin":"amss.bin",
        selector==2 ? "phy_ucode20.elf":"phy_ucode.elf", "hes_w00_bdwlan.elf"};
    assert(calls<3 && !strcmp(name,names[calls]));
    const unsigned at=calls++;
    *data=blobs[at]; *bytes=sizeof(blobs[at]);
    if(at==fault_at) {
        if(fault==1) return -2;
        if(fault==2) *data=NULL;
        if(fault==3) *bytes=0;
        if(fault==4) *bytes=(8u<<20)+1;
    }
    return 0;
}
int main(void) {
    uint32_t decoded=0xa5a5;
    assert(!hes_honor_wifi_selector(0x12340201,false,&decoded) && decoded==0xa5a5);
    assert(!hes_honor_wifi_selector(UINT32_MAX,true,&decoded) && decoded==0xa5a5);
    assert(!hes_honor_wifi_selector(0x12340201,true,NULL));
    for(unsigned i=0;i<16;++i) {
        assert(hes_honor_wifi_selector(0xabcdf055u|(i<<8),true,&decoded) && decoded==i);
    }
    struct hes_honor_wifi_firmware out, saved;
    memset(&out,0xa5,sizeof(out)); saved=out;
    assert(!hes_honor_wifi_firmware_load(2,false,get,&out) && !calls);
    assert(!hes_honor_wifi_firmware_load(UINT32_MAX,true,get,&out) && !calls);
    assert(!hes_honor_wifi_firmware_load(16,true,get,&out) && !calls);
    assert(!hes_honor_wifi_firmware_load(2,true,NULL,&out) && !calls);
    assert(!hes_honor_wifi_firmware_load(2,true,get,NULL) && !calls);
    assert(!memcmp(&out,&saved,sizeof(out)));
    for(selector=0;selector<16;++selector) {
        for(fault=1;fault<=4;++fault) for(fault_at=0;fault_at<3;++fault_at) {
            calls=0;
            assert(!hes_honor_wifi_firmware_load(selector,true,get,&out));
            assert(calls==fault_at+1 && !memcmp(&out,&saved,sizeof(out)));
        }
        calls=fault=0;
        assert(hes_honor_wifi_firmware_load(selector,true,get,&out) && calls==3);
        assert(out.selector==selector && out.amss.data==blobs[0] && out.amss.bytes==8);
        assert(out.m3.data==blobs[1] && out.m3.bytes==8);
        assert(out.board.data==blobs[2] && out.board.bytes==8);
        out=saved;
    }
    puts("Honor Wi-Fi firmware: observed selector, paired original names and failure atomicity passed.");
}
