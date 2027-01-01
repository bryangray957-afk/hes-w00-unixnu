/* HES .117 OEM config over the real GLINK transport with two in-memory peers. */
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "QcomGlink.h"
#include "battery-packets.inc"

enum { FIFO=16384 };
static QcomGlink ap,peer;
static uint8_t tx[FIFO],rx[FIFO],apBuf[4*1024],remoteBuf[2*8192];
static volatile uint32_t desc[4];
static const uint32_t ack[]={0x800e,1,0x10003,0};
static unsigned seen,accepted;

static void poll_pair(void) {
    for(unsigned n=0;n<20;++n) {
        const int a=qcom_glink_poll(&ap);
        const int b=qcom_glink_poll(&peer);
        assert(a>=0 && b>=0);
        if(!a && !b && n>=3)return;
    }
    assert(!"GLINK did not settle");
}
static void observe(void *ctx,QcomGlinkChannel *ch,const uint8_t *p,uint32_t n) {
    assert(ch && ch->up);
    if(ctx==&peer) {
        if(seen++%2)assert(n==8020 && !memcmp(p,hesQbgProfile,n));
        else assert(n==532 && !memcmp(p,hesBatteryModel,n));
    }else{
        assert(ctx==&ap && n==16 && !memcmp(p,ack,n));
        ++accepted;
    }
}
int main(void) {
    QcomGlinkFifo a={&desc[1],&desc[0],tx,FIFO},b={&desc[3],&desc[2],rx,FIFO};
    qcom_glink_init(&ap,a,b,NULL,NULL);
    qcom_glink_init(&peer,b,a,NULL,NULL);
    const QcomGlinkClient cb={NULL,observe};
    const char *name="PMIC_RTR_SOCCP_APPS";
    QcomGlinkChannel *c=qcom_glink_channel(&ap,name,1024,4,apBuf,&cb,&ap,0);
    QcomGlinkChannel *d=qcom_glink_channel(&peer,name,8192,2,remoteBuf,&cb,&peer,1);
    assert(c && d);
    poll_pair();
    assert(c->up && d->up);
    for(unsigned i=0;i<16;++i){
        assert(qcom_glink_send(&ap,c,hesBatteryModel,sizeof hesBatteryModel)==QcomGlinkOk);
        poll_pair();
        assert(qcom_glink_send(&ap,c,hesQbgProfile,sizeof hesQbgProfile)==QcomGlinkOk);
        poll_pair();
        assert(qcom_glink_send(&peer,d,ack,sizeof ack)==QcomGlinkOk);
        poll_pair();
    }
    assert(seen==32 && accepted==16 && !ap.dropped && !peer.dropped);
    /* A small intent must not receive any fragment of the profile. */
    for(unsigned i=0;i<QCOM_GLINK_MAX_REMOTE_INTENTS;++i)c->remote[i].size=1024;
    assert(qcom_glink_send(&ap,c,hesQbgProfile,sizeof hesQbgProfile)==QcomGlinkAgain);
    poll_pair();
    assert(seen==32);
    puts("HES GLINK: 16 KiB FIFO wrap, 532/8020 byte messages, ACKs and small-intent refusal OK");
}
