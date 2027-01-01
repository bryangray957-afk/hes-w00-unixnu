/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static uint8_t cached[672];
static uint32_t length;
static int result,calls,empty;
int baldur_addon_fw_get_cached(const char *name,const uint8_t **out,uint32_t *bytes){
    assert(strcmp(name,"usb-qmp.bin")==0);++calls;
    *out=empty?NULL:cached;*bytes=length;return result;
}
int hes_honor_usb_read_tuning(void *,unsigned);
int main(void){
    uint8_t out[672],before[672];
    memset(out,0xa5,sizeof(out));memcpy(before,out,sizeof(out));
    assert(hes_honor_usb_read_tuning(NULL,672));
    assert(hes_honor_usb_read_tuning(out,671));assert(!calls);
    for(unsigned i=0;i<sizeof(cached);++i)cached[i]=(uint8_t)i;
    for(unsigned i=0;i<700;++i){
        if(i==672)continue;
        length=i;assert(hes_honor_usb_read_tuning(out,672));
        assert(!memcmp(out,before,sizeof(out)));
    }
    length=672;empty=1;assert(hes_honor_usb_read_tuning(out,672));
    assert(!memcmp(out,before,sizeof(out)));
    empty=0;result=-2;assert(hes_honor_usb_read_tuning(out,672)==-2);
    assert(!memcmp(out,before,sizeof(out)));
    result=0;assert(!hes_honor_usb_read_tuning(out,672));
    assert(!memcmp(out,cached,sizeof(out)));
    puts("Honor USB tuning: cached addon read, exact size and no output on failure passed");
}
