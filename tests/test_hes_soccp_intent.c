/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Exercise the real transport API and wire frames using RAM FIFOs only. */
#include "HesSoccpGlink.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { FIFO=16384, PEER=7 };
static uint32_t ram[HES_SMEM_BYTES/4], ipcc[4], mutex;
static uint32_t *desc;
static uint8_t *tx, *rx;
static unsigned requests, data_count, last_request, last_data_size, last_data_id;
static uint8_t last_data[HES_SOCCP_MAX_PACKET];

static void put32(uint8_t *p, uint32_t v) {
    for (unsigned i=0;i<4;i++) p[i]=(uint8_t)(v>>(8*i));
}
static uint32_t get32(const uint8_t *p) {
    return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static void push(unsigned cmd,unsigned cid,unsigned arg,const void *payload,unsigned n) {
    uint8_t frame[1100]={0};
    assert(n+8<=sizeof frame);
    put32(frame,cmd|(cid<<16));put32(frame+4,arg);
    if(n)memcpy(frame+8,payload,n);
    const unsigned bytes=8+((n+7)&~7U), head=desc[3];
    assert((head+FIFO-desc[2])%FIFO+bytes+8<FIFO);
    for(unsigned i=0;i<bytes;i++)rx[(head+i)%FIFO]=frame[i];
    desc[3]=(head+bytes)%FIFO;
}
static void drain(void) {
    while(desc[0]!=desc[1]) {
        uint8_t frame[1100];
        for(unsigned i=0;i<sizeof frame;i++)frame[i]=tx[(desc[0]+i)%FIFO];
        const unsigned cmd=get32(frame)&0xffff,arg=get32(frame+4);
        unsigned n=8;
        if(cmd==2)n+=((arg&0xffff)+7)&~7U;
        else if(cmd==5)n+=8*arg;
        else if(cmd==7){requests++;last_request=arg;}
        else if(cmd==9) {
            last_data_size=get32(frame+8);last_data_id=arg;
            assert(last_data_size<=sizeof last_data && get32(frame+12)==0);
            memcpy(last_data,frame+16,last_data_size);
            data_count++;n+=8+((last_data_size+7)&~7U);
        }
        assert(n<FIFO && n<=(desc[1]+FIFO-desc[0])%FIFO);
        desc[0]=(desc[0]+n)%FIFO;
    }
}
static enum hes_soccp_result poll_at(uint64_t now) {
    struct hes_power_poll out;
    const enum hes_soccp_result rc=hes_soccp_poll(now,&out);
    drain();return rc;
}
static void offer(unsigned size,unsigned id) {
    uint8_t pair[8];put32(pair,size);put32(pair+4,id);
    push(5,PEER,1,pair,sizeof pair);
}
static void setup(bool battery) {
    memset(ram,0,sizeof ram);memset(ipcc,0,sizeof ipcc);mutex=0;
    requests=data_count=last_request=last_data_size=last_data_id=0;
    uint32_t *toc=ram+(HES_SMEM_BYTES-4096)/4,*part=ram+1024;
    toc[0]=0x434f5424;toc[1]=toc[2]=1;toc[8]=4096;
    toc[9]=part[2]=part[4]=65536;toc[11]=part[1]=19U<<16;
    part[0]=0x54525024;part[3]=32+16+FIFO;
    part[8]=(480U<<16)|0xa5a5;part[9]=FIFO;
    rx=(uint8_t *)(part+12);desc=(uint32_t *)(rx+FIFO)+4;
    tx=(uint8_t *)(desc+12);
    assert(hes_soccp_set_client(0,NULL,NULL,NULL));
    assert(hes_soccp_init(ram,sizeof ram,ipcc,&mutex));
    hes_soccp_set_battmgr_enabled(battery);
    assert(poll_at(98)==HES_SOCCP_WAIT);
    push(1,1,1,NULL,0);
    push(2,PEER,sizeof(HES_PMIC_GLINK_CHANNEL),HES_PMIC_GLINK_CHANNEL,sizeof(HES_PMIC_GLINK_CHANNEL));
    assert(poll_at(99)==HES_SOCCP_WAIT);
    push(4,1,0,NULL,0);
    assert(poll_at(100)==HES_SOCCP_READY);
    assert(hes_soccp_is_up());
}
static int send_size(unsigned bytes) {
    uint8_t payload[HES_SOCCP_MAX_PACKET];
    assert(bytes<=sizeof payload);
    for(unsigned i=0;i<bytes;i++)payload[i]=(uint8_t)(i*13U+3U);
    put32(payload,32779);
    int rc=hes_soccp_send_raw(payload,bytes);
    drain();return rc;
}
static void test_missing_ack_and_backoff(void) {
    setup(false);
    assert(send_size(544)==-2 && requests==1 && last_request==544);
    const unsigned delay[]={1000,4000,15000,60000,60000};
    uint64_t now=100;
    for(unsigned i=0;i<sizeof delay/sizeof *delay;i++) {
        for(unsigned n=0;n<10;n++)assert(send_size(544)==-2);
        assert(requests==i+1);
        assert(poll_at(now+delay[i]-1)==HES_SOCCP_READY);
        assert(send_size(544)==-2 && requests==i+1);
        assert(poll_at(now+delay[i])==HES_SOCCP_READY);
        assert(send_size(544)==-2 && requests==i+2 && last_request==544);
        now+=delay[i];
    }
    assert(!data_count && hes_soccp_is_up());
}
static void test_ack_is_not_a_buffer(void) {
    for(unsigned ack=0;ack<=1;ack++) {
        setup(false);assert(send_size(544)==-2);
        push(8,PEER,ack,NULL,0);
        assert(poll_at(101)==HES_SOCCP_READY);
        assert(send_size(544)==-2 && requests==1);
        assert(poll_at(1100)==HES_SOCCP_READY);
        assert(send_size(544)==-2 && requests==2);
        /* A delayed ACK for the previous request cannot retire the new one. */
        push(8,PEER,ack,NULL,0);push(8,PEER+1,ack,NULL,0);
        assert(poll_at(1101)==HES_SOCCP_READY);
        assert(send_size(544)==-2 && requests==2 && !data_count);
    }
}
static void test_small_busy_and_duplicate_intents(void) {
    setup(false);assert(send_size(544)==-2 && requests==1);
    offer(64,23);assert(poll_at(101)==HES_SOCCP_READY);
    assert(send_size(544)==-2 && requests==1 && !data_count);
    assert(send_size(24)==0 && data_count==1);
    /* A small payload did not satisfy the outstanding 544-byte request. */
    assert(send_size(544)==-2 && requests==1);
    offer(544,24);assert(poll_at(102)==HES_SOCCP_READY);
    assert(data_count==1); /* advertisements never send DATA */
    assert(send_size(544)==0 && data_count==2 && last_data_size==544 && last_data_id==24);
    for(unsigned i=4;i<544;i++)assert(last_data[i]==(uint8_t)(i*13U+3U));
    /* Re-advertising a busy ID, even at a larger size, cannot free/resize it. */
    offer(640,24);assert(poll_at(103)==HES_SOCCP_READY);
    assert(send_size(640)==-2 && requests==2 && data_count==2);
    push(14,PEER,24,NULL,0);assert(poll_at(104)==HES_SOCCP_READY);
    assert(send_size(640)==-2 && requests==2); /* retained size is still 544 */
    assert(send_size(544)==0 && data_count==3);
    assert(send_size(640)==-2 && requests==2); /* 544 DATA did not satisfy 640 */
    /* Non-reusable DONE invalidates the grant; only a real advertisement restores it. */
    push(6,PEER,24,NULL,0);assert(poll_at(105)==HES_SOCCP_READY);
    assert(send_size(544)==-2 && data_count==3);
    offer(640,24);assert(poll_at(106)==HES_SOCCP_READY);
    assert(send_size(640)==0 && data_count==4 && last_data_size==640);
    /* A usable new grant resets timeout escalation for the next unmet request. */
    assert(send_size(640)==-2 && requests==3);
    assert(poll_at(1106)==HES_SOCCP_READY);
    assert(send_size(640)==-2 && requests==4);
}
static void test_shared_scalar_and_raw_requests(void) {
    setup(true);
    assert(requests==1 && last_request==HES_BATTMGR_PACKET_BYTES);
    assert(send_size(544)==-2 && requests==1);
    push(8,PEER,0,NULL,0);assert(poll_at(101)==HES_SOCCP_READY);
    assert(requests==1 && send_size(544)==-2 && requests==1);
    offer(64,23);assert(poll_at(102)==HES_SOCCP_READY);
    assert(data_count==1 && last_data_size==24 && last_data_id==23);
    assert(send_size(544)==-2 && requests==2 && last_request==544);
    assert(poll_at(1602)==HES_SOCCP_LOST); /* scalar deadline remains bounded */
    assert(!hes_soccp_is_up() && send_size(544)==-1);
}
static void test_grant_at_timeout_boundary(void) {
    setup(false);assert(send_size(544)==-2 && requests==1);
    offer(544,24);
    /* Expiry is processed before receive. A real late grant still restores
     * the baseline backoff, without transmitting DATA or a request itself. */
    assert(poll_at(1100)==HES_SOCCP_READY && requests==1 && !data_count);
    assert(send_size(544)==0 && data_count==1);
    assert(send_size(544)==-2 && requests==2);
    assert(poll_at(2100)==HES_SOCCP_READY);
    assert(send_size(544)==-2 && requests==3);
}
static void test_data_backpressure(void) {
    setup(false);offer(544,24);assert(poll_at(101)==HES_SOCCP_READY);
    const uint32_t head=desc[1];desc[0]=(head+32)%FIFO;
    uint8_t payload[544]={0};put32(payload,32779);
    for(unsigned i=0;i<4;i++)
        assert(hes_soccp_send_raw(payload,sizeof payload)==-2 && desc[1]==head);
    desc[0]=head;
    assert(send_size(544)==0 && data_count==1 && !requests);
    assert(send_size(544)==-2 && data_count==1 && requests==1);
    assert(poll_at(1101)==HES_SOCCP_READY);
    assert(send_size(544)==-2 && data_count==1 && requests==2);
}
static void test_small_grant_at_expiry_preserves_backoff(void) {
    setup(false);assert(send_size(544)==-2 && requests==1);
    offer(64,23);assert(poll_at(1100)==HES_SOCCP_READY);
    assert(send_size(544)==-2 && requests==2);
    assert(poll_at(2100)==HES_SOCCP_READY);
    assert(send_size(544)==-2 && requests==2);
    assert(poll_at(5100)==HES_SOCCP_READY);
    assert(send_size(544)==-2 && requests==3 && !data_count);
}
static void test_request_backpressure_and_clock(void) {
    setup(false);
    /* An unsubmitted request cannot consume the one outstanding slot. */
    const uint32_t head=desc[1];desc[0]=(head+8)%FIFO;
    uint8_t payload[544]={0};
    assert(hes_soccp_send_raw(payload,sizeof payload)==-2 && desc[1]==head);
    desc[0]=head;
    assert(send_size(544)==-2 && requests==1);
    assert(poll_at(99)==HES_SOCCP_ERROR); /* monotonic clock regression */
    assert(!hes_soccp_is_up() && send_size(544)==-1);
    setup(false);
    assert(poll_at(UINT64_MAX-500)==HES_SOCCP_READY);
    assert(send_size(544)==-2 && requests==1);
    assert(poll_at(UINT64_MAX)==HES_SOCCP_READY);
    assert(send_size(544)==-2 && requests==1); /* addition never wraps expiry */
}
static void test_full_table_and_reconnect(void) {
    setup(false);
    for(unsigned i=1;i<=48;i++)offer(64,i);
    assert(poll_at(101)==HES_SOCCP_READY);
    for(unsigned i=0;i<48;i++)assert(send_size(24)==0);
    assert(send_size(544)==-2 && requests==1);
    offer(544,99);assert(poll_at(102)==HES_SOCCP_READY);
    assert(send_size(544)==-2 && requests==1 && data_count==48);
    assert(poll_at(1101)==HES_SOCCP_READY);
    assert(send_size(544)==-2 && requests==2);
    push(3,PEER,0,NULL,0);assert(poll_at(1102)==HES_SOCCP_LOST);
    push(2,PEER,sizeof(HES_PMIC_GLINK_CHANNEL),HES_PMIC_GLINK_CHANNEL,sizeof(HES_PMIC_GLINK_CHANNEL));
    assert(poll_at(1103)==HES_SOCCP_WAIT);
    push(4,1,0,NULL,0);assert(poll_at(1104)==HES_SOCCP_READY);
    assert(send_size(544)==-2 && requests==3);
    assert(poll_at(2104)==HES_SOCCP_READY);
    assert(send_size(544)==-2 && requests==4); /* a new epoch resets backoff */
}
int main(void) {
    test_missing_ack_and_backoff();test_ack_is_not_a_buffer();
    test_small_busy_and_duplicate_intents();test_shared_scalar_and_raw_requests();
    test_grant_at_timeout_boundary();
    test_data_backpressure();
    test_small_grant_at_expiry_preserves_backoff();
    test_request_backpressure_and_clock();test_full_table_and_reconnect();
    puts("SOCCP intent recovery: shared requests, bounded backoff, ACK loss, busy buffers, full size, FIFO pressure and reconnect passed");
    return 0;
}
