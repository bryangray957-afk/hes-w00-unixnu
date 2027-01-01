// Exercise the real host's pre-transfer control requests without opening USB.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include "../usb/HesBulkAbi.h"
#include "../scripts/hes-usb-host.h"

static unsigned step,fail_at,fault;
static IOReturn control(void *self, UInt8 pipe, IOUSBDevRequestTO *q){
    static const unsigned address[]={0,HES_BULK_OUT,HES_BULK_IN};
    assert(self && !pipe && step<3 && q->pData && !q->wValue && q->wIndex==address[step]);
    assert(q->bmRequestType==(step?0x82:0x81) && q->bRequest==(step?0:10));
    assert(q->wLength==(step?2:1) && q->noDataTimeout && q->completionTimeout);
    uint8_t *bytes=q->pData;
    bytes[0]=step?0:HES_BULK_ALT;
    if(step)bytes[1]=0;
    q->wLenDone=q->wLength;
    if(step++==fail_at){
        if(fault==0)return kIOReturnNotResponding;
        if(fault==1)--q->wLenDone;
        if(fault==2)bytes[0]^=1;
        if(fault==3)bytes[1]=1;
    }
    return kIOReturnSuccess;
}
int main(void){
    (void)connect_link;(void)disconnect_link;(void)exchange_block;
    IOUSBInterfaceInterface500 mock={0},*p=&mock;
    mock.ControlRequestTO=control;
    fail_at=3;
    assert(confirm_endpoints(&p) && step==3);
    for(fail_at=0;fail_at<3;fail_at++)
        for(fault=0;fault<(fail_at?4u:3u);fault++){
            step=0;
            assert(!confirm_endpoints(&p) && step==fail_at+1);
        }
    puts("HES host alternate, both bulk endpoints, stall, short and error replies OK");
}
