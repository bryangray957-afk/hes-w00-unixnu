/* HES .117 OEM config over the real GLINK transport with two in-memory peers. */
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "QcomGlink.h"
#include "HesSoccpGrant.h"
#include "battery-packets.inc"

enum { FIFO=16384 };
static QcomGlink ap,peer;
static uint8_t tx[FIFO],rx[FIFO],apBuf[4*1024],remoteBuf[2*8192];
static volatile uint32_t desc[4];
static const uint32_t ack[]={0x800e,1,0x10003,0};
static unsigned seen,accepted;
static uint8_t ucsi[544];
static unsigned writes;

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
        if(n==sizeof ucsi){assert(!memcmp(p,ucsi,n));++writes;return;}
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
    // A short SOCCP grant cannot accept a v2 control message. Lose the
    // first four responses. Only buffer requests may be retried, even
    // across a normal 32-bit millisecond wrap.
    HesSoccpGrant timer={0};
    uint64_t stamp=UINT32_MAX-80u;
    const unsigned gaps[]={1000,4000,15000,60000,60000};
    for(unsigned k=0;k<QCOM_GLINK_MAX_REMOTE_INTENTS;++k)c->remote[k].size=64;
    for(unsigned k=0;k<sizeof gaps/sizeof *gaps;++k){
        const uint32_t old=*ap.tx.head;
        assert(qcom_glink_send(&ap,c,ucsi,sizeof ucsi)==QcomGlinkAgain && c->intent_asked);
        assert((*ap.tx.head+FIFO-old)%FIFO==8);
        assert(!hes_soccp_grant_tick(&timer,&c->intent_asked,stamp));
        assert(!hes_soccp_grant_tick(&timer,&c->intent_asked,stamp+gaps[k]-1));
        assert(qcom_glink_send(&ap,c,ucsi,sizeof ucsi)==QcomGlinkAgain);
        assert((*ap.tx.head+FIFO-old)%FIFO==8 && !writes);
        stamp+=gaps[k];
        assert(hes_soccp_grant_tick(&timer,&c->intent_asked,stamp) && !c->intent_asked);
        // Discard the 8-byte request at the simulated remote.
        *peer.rx.tail=*peer.rx.head;
    }
    // Late grant, followed by an ordinary successful data send. No
    // extra packet is queued when the old timer would have expired.
    assert(c->remote[0].valid && !c->remote[0].busy);
    c->remote[0].size=sizeof ucsi;
    assert(!hes_soccp_grant_tick(&timer,&c->intent_asked,++stamp) && !timer.backoff);
    assert(qcom_glink_send(&ap,c,ucsi,sizeof ucsi)==QcomGlinkOk);
    assert(c->remote[0].busy);
    assert(!hes_soccp_grant_tick(&timer,&c->intent_asked,stamp+120000));
    assert(c->remote[0].busy);
    poll_pair();
    assert(writes==1 && seen==32 && accepted==16 && !ap.dropped && !peer.dropped);
    puts("HES SOCCP: lost grant, 1/4/15/60s retry, no truncation, one 544-byte delivery and no payload replay OK");
    puts("HES GLINK: 16 KiB FIFO wrap, 532/8020 byte messages, ACKs and small-intent refusal OK");
}
