// SPDX-License-Identifier: BSD-2-Clause-Patent
// Two in-memory GLINK endpoints. Include the generated source so partial
// FIFO fragments and TX backpressure also use the shipping handlers.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "QcomGlink.c"

enum { FIFO=65536 };
static uint8_t txRing[FIFO],rxRing[FIFO],pool[HES_QRTR_BYTES],data[HES_QRTR_LIMIT],other[4096];
static volatile uint32_t desc[4];
static QcomGlink ap,adsp;
static QcomGlinkChannel *host,*peer;
static unsigned delivered,expected;
static void accept(void *ctx,QcomGlinkChannel *c,const uint8_t *p,uint32_t n){
    assert(ctx==&ap && c==host && n==expected && !memcmp(p,data,n));
    ++delivered;
}
static void pump(void){
    for(unsigned n=0;n<16;n++){
        int a=qcom_glink_poll(&ap),b=qcom_glink_poll(&adsp);
        assert(a>=0 && b>=0);
        if(!a && !b && n>=3)return;
    }
    assert(!"GLINK failed to drain");
}
static void part(unsigned type,unsigned id,unsigned start,unsigned count,unsigned left){
    uint8_t header[16]={0};
    put32(header,(peer->lcid<<16)|type);
    put32(header+4,id);
    put32(header+8,count);
    put32(header+12,left);
    assert(start+count<=sizeof data && !tx(&adsp,header,16,data+start,count));
}
static void verify(unsigned reuse){
    memset((void *)desc,0,sizeof desc);
    QcomGlinkFifo a={&desc[1],&desc[0],txRing,FIFO},b={&desc[3],&desc[2],rxRing,FIFO};
    qcom_glink_init(&ap,a,b,NULL,NULL);
    qcom_glink_init(&adsp,b,a,NULL,NULL);
    adsp.features=ap.features=reuse;
    const QcomGlinkClient cb={NULL,accept};
    host=qcom_glink_channel(&ap,"IPCRTR",HES_QRTR_LIMIT,HES_QRTR_COUNT,pool,&cb,&ap,0);
    peer=qcom_glink_channel(&adsp,"IPCRTR",2048,2,other,&cb,&adsp,1);
    assert(host && peer);
    pump();
    assert(host->up && peer->up);
    unsigned total=0;
    for(unsigned i=0;i<10;i++){
        unsigned n=i<5?2048:i<8?8192:17408;
        assert(hes_rx_capacity(host,i)==n && hes_rx_offset(host,i)==total);
        assert(peer->remote[i].valid && peer->remote[i].size==n && peer->remote[i].id==i+1);
        total+=n;
    }
    assert(total==sizeof pool && !hes_rx_capacity(host,10));
    assert(hes_rx_bytes("IPCRTR",17408,10)==sizeof pool);
    assert(hes_rx_bytes("IPCRTR2",17408,10)==174080 && hes_rx_bytes("IPCRTR",1024,4)==4096);
    unsigned before=delivered;
    const unsigned sizes[]={1,1200,1201,2048,2049,8192,8193,16384,17408};
    for(unsigned repeat=0;repeat<11;repeat++){
        for(unsigned i=0;i<sizeof sizes/sizeof *sizes;i++){
            expected=sizes[i];
            assert(!qcom_glink_send(&adsp,peer,data,expected));
            pump();
            assert(delivered==++before);
        }
    }
    // Interleave fragments belonging to different buffer IDs.
    part(QCOM_GLINK_TX_DATA,10,0,91,17317);
    part(QCOM_GLINK_TX_DATA,1,0,17,2031);
    pump();
    assert(delivered==before);
    expected=2048;
    part(QCOM_GLINK_TX_DATA_CONT,1,17,2031,0);
    pump();
    assert(delivered==++before);
    expected=17408;
    part(QCOM_GLINK_TX_DATA_CONT,10,91,17317,0);
    pump();
    assert(delivered==++before);
    // Size checks apply to the selected buffer. A continuation cannot
    // shorten a message or be delivered as a stand-alone tail.
    part(QCOM_GLINK_TX_DATA,1,0,2047,2);
    part(QCOM_GLINK_TX_DATA_CONT,1,2047,2,0);
    part(QCOM_GLINK_TX_DATA_CONT,6,0,32,0);
    part(QCOM_GLINK_TX_DATA,7,0,24,9);
    part(QCOM_GLINK_TX_DATA_CONT,7,24,8,0);
    part(QCOM_GLINK_TX_DATA,9,0,1,UINT32_MAX);
    part(QCOM_GLINK_TX_DATA_CONT,9,0,1,0);
    pump();
    assert(delivered==before && ap.dropped==4);
    // Simulate an exhausted return FIFO. No second callback or early reuse.
    expected=48;
    assert(!qcom_glink_send(&adsp,peer,data,expected));
    const uint32_t saved=*ap.tx.tail;
    *ap.tx.tail=(*ap.tx.head+24)%FIFO;
    assert(qcom_glink_poll(&ap)==1 && delivered==++before);
    unsigned pending=0;
    for(unsigned i=0;i<10;i++)pending+=host->local[i].busy==2;
    assert(pending==1);
    assert(!qcom_glink_poll(&ap) && delivered==before);
    *ap.tx.tail=saved;
    pump();
    for(unsigned i=0;i<10;i++)assert(!host->local[i].busy && host->local[i].advertised);
    assert(delivered==before);
    assert(!qcom_glink_send(&adsp,peer,data,expected));
    pump();
    assert(delivered==++before);
}
int main(void){
    for(unsigned i=0;i<sizeof data;i++)data[i]=(uint8_t)(i*13u+3);
    verify(0);
    verify(1);
    printf("HES .117 GLINK: 10 intents, %zu bytes, %u deliveries, wrap, interleaved fragments, bad tails and TX stalls OK\n",
           sizeof pool,delivered);
}
