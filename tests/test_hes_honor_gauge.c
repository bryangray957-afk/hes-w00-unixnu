/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Independent .117 wire fixtures and the real shared SOCCP transport.
 * RAM substitutes for the FIFOs only; no hardware readiness is asserted. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "HesSoccpGlink.h"

static void put32(uint8_t *p, uint32_t v)
{
    for (unsigned i=0;i<4;i++) p[i]=(uint8_t)(v>>(8*i));
}
static uint32_t get32(const uint8_t *p)
{
    return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static void fixture(uint8_t p[532], unsigned full)
{
    memset(p,0xa5,532); /* padding is not a measurement or status */
    put32(p,0x800e); put32(p+4,1); put32(p+8,0x10000); put32(p+12,7);
    put32(p+16,1); put32(p+20,5000); put32(p+36,full); put32(p+48,5000);
    put32(p+528,48);
}
static void codec(void)
{
    const uint8_t request[20]={14,128,0,0,1,0,0,0,0,0,1,0,7,0,0,0,48,0,0,0};
    uint8_t storage[535], encoded[22];
    uint8_t *p=storage+1;
    struct hes_honor_gauge sample={123,456,789}, before=sample;
    memset(encoded,0xcc,sizeof encoded);
    assert(hes_power_gauge_request(encoded+1,20));
    assert(!memcmp(encoded+1,request,20) && encoded[0]==0xcc && encoded[21]==0xcc);
    for(unsigned n=0;n<20;n++)assert(!hes_power_gauge_request(encoded+1,n));
    assert(!hes_power_gauge_request(NULL,20));
    fixture(p,10000);
    assert(hes_power_gauge_response(p,532,&sample)==HES_HONOR_GAUGE_VALID);
    assert(sample.capacity_hundredths==5000 && sample.full_mah==10000 && sample.remaining_mah==5000);
    before=sample;
    for(unsigned n=0;n<=533;n++){
        if(n==532)continue;
        assert(hes_power_gauge_response(p,n,&sample)!=HES_HONOR_GAUGE_VALID);
        assert(!memcmp(&sample,&before,sizeof sample));
    }
    const unsigned offsets[]={0,4,8,12,16,528};
    for(unsigned i=0;i<sizeof offsets/sizeof *offsets;i++){
        fixture(p,10000); put32(p+offsets[i],0xffffffff);
        assert(hes_power_gauge_response(p,532,&sample)!=HES_HONOR_GAUGE_VALID);
    }
    const unsigned bad[][2]={{20,10001},{20,0xffffffff},{36,4000},{36,999},
        {36,20001},{48,10001},{48,0xffffffff}};
    for(unsigned i=0;i<sizeof bad/sizeof *bad;i++){
        fixture(p,10000);put32(p+bad[i][0],bad[i][1]);
        assert(hes_power_gauge_response(p,532,&sample)==HES_HONOR_GAUGE_REJECTED);
    }
    fixture(p,10000);put32(p+20,0);put32(p+48,0);
    assert(hes_power_gauge_response(p,532,&sample)==HES_HONOR_GAUGE_VALID && !sample.capacity_hundredths);
    put32(p+20,10000);put32(p+48,10000);
    assert(hes_power_gauge_response(p,532,&sample)==HES_HONOR_GAUGE_VALID && sample.capacity_hundredths==10000);
    assert(hes_power_gauge_response(NULL,532,&sample)==HES_HONOR_GAUGE_IGNORE);
    assert(hes_power_gauge_response(p,532,NULL)==HES_HONOR_GAUGE_IGNORE);
}

static uint32_t ram[HES_SMEM_BYTES/4], ipcc[4], mutex;
static uint32_t *desc,*tx,*rx, peer_tail, remote_cid;
static unsigned scalar_count,gauge_count,close_count,aux_count,scenario;
static uint64_t now;
static uint8_t late[532];
static bool hold_intent;

static void push(unsigned cmd,unsigned id,unsigned arg,const void *data,unsigned bytes)
{
    uint8_t frame[1100]={0};
    assert(bytes+8<=sizeof frame);
    put32(frame,cmd|(id<<16));put32(frame+4,arg);
    if(bytes)memcpy(frame+8,data,bytes);
    unsigned n=8+((bytes+7)&~7U), head=desc[3];
    assert((head+4096-desc[2])%4096+n+8<4096);
    for(unsigned i=0;i<n;i++)((uint8_t *)rx)[(head+i)%4096]=frame[i];
    desc[3]=(head+n)%4096;
}
static void packet(unsigned intent,unsigned cmd,const uint8_t *p,unsigned n,unsigned left)
{
    uint8_t payload[1040];assert(n+8<=sizeof payload);
    put32(payload,n);put32(payload+4,left);memcpy(payload+8,p,n);
    push(cmd,remote_cid,intent,payload,n+8);
}
static void aux_rx(void *ctx,const uint8_t *p,uint32_t n)
{
    (void)ctx;assert(n==544 && get32(p)==32779);aux_count++;
}
static void peer(void)
{
    while(peer_tail!=desc[1]){
        const uint8_t *p=(const uint8_t *)tx+peer_tail;
        unsigned cmd=get32(p)&0xffff,id=get32(p)>>16,arg=get32(p+4),n=8;
        if(cmd==2)n+=((arg&0xffff)+7)&~7U;
        else if(cmd==5)n+=arg*8;
        else if(cmd==9){
            unsigned bytes=get32(p+8);n+=8+((bytes+7)&~7U);
            assert(id==1 && get32(p+12)==0);
            const uint8_t *request=p+16;
            if(bytes==24){
                enum hes_power_field field;
                static const int32_t values[]={1,1,5000,4200000,-250,2700,1,9000000,2000000};
                uint8_t response[24];
                assert(hes_power_decode_request(request,24,&field));
                scalar_count++;
                if(scenario==4 && scalar_count==9)hold_intent=true;
                if(!hold_intent)push(14,remote_cid,arg,NULL,0);
                assert(hes_power_encode_response(response,sizeof response,field,values[field],0));
                packet(1,9,response,sizeof response,0);
            }else{
                const uint8_t want[20]={14,128,0,0,1,0,0,0,0,0,1,0,7,0,0,0,48,0,0,0};
                uint8_t response[532];
                assert(bytes==20 && !memcmp(request,want,20));
                assert(scalar_count%10==9); /* final ONLINE follows the OEM query */
                gauge_count++;
                push(14,remote_cid,arg,NULL,0);
                fixture(response,scenario==2 && gauge_count==1 ? 4000 : 10000);
                if(scenario==3){memcpy(late,response,532);}
                else if(scenario==1){
                    uint8_t ucsi[544]={0};put32(ucsi,32779);
                    packet(1,9,response,100,432);
                    packet(2,9,ucsi,sizeof ucsi,0);
                    packet(1,12,response+100,432,0);
                }else{
                    if(scenario==5){
                        put32(response+12,0x18);packet(1,9,response,532,0);put32(response+12,7);
                    }
                    packet(1,9,response,532,0);
                }
            }
        }else if(cmd==3)close_count++;
        peer_tail=(peer_tail+n)%0x4000;desc[0]=peer_tail;
    }
}
static enum hes_soccp_result step(struct hes_power_poll *out)
{
    enum hes_soccp_result rc=hes_soccp_poll(now++,out);
    peer();return rc;
}
static void open_peer(unsigned cid,struct hes_power_poll *out)
{
    remote_cid=cid;
    push(1,1,1,NULL,0);
    push(2,cid,sizeof(HES_PMIC_GLINK_CHANNEL),HES_PMIC_GLINK_CHANNEL,sizeof(HES_PMIC_GLINK_CHANNEL));
    (void)step(out);
    push(4,1,0,NULL,0);
    const uint32_t intent[]={64,23};push(5,cid,1,intent,sizeof intent);
    (void)step(out);
}
static void setup(unsigned test,struct hes_power_poll *out)
{
    memset(ram,0,sizeof ram);memset(ipcc,0,sizeof ipcc);mutex=0;
    peer_tail=0;scalar_count=gauge_count=close_count=aux_count=0;scenario=test;now=1;hold_intent=false;
    uint32_t *toc=ram+(HES_SMEM_BYTES-4096)/4,*part=ram+1024;
    toc[0]=0x434f5424;toc[1]=toc[2]=1;toc[8]=4096;toc[9]=32768;toc[11]=19U<<16;
    part[0]=0x54525024;part[1]=19U<<16;part[2]=part[4]=32768;part[3]=32+16+4096;
    part[8]=(480U<<16)|0xa5a5;part[9]=4096;
    rx=part+12;desc=rx+1024+4;tx=desc+8+4;
    assert(hes_soccp_set_client(0,NULL,NULL,NULL));
    assert(hes_soccp_init(ram,sizeof ram,ipcc,&mutex));
    assert(hes_soccp_set_client(32779,NULL,aux_rx,NULL));
    assert(!hes_soccp_set_client(0x800e,NULL,aux_rx,NULL));
    if(test)hes_soccp_set_gauge_enabled(true);
    (void)step(out);open_peer(7,out);
}
static void until_sample(struct hes_power_poll *out)
{
    for(unsigned i=0;i<2000;i++){
        enum hes_soccp_result rc=step(out);
        assert(rc!=HES_SOCCP_ERROR && rc!=HES_SOCCP_LOST);
        if(rc==HES_SOCCP_SAMPLE)return;
    }
    assert(!"no sample within 2000 ticks");
}
static void transport(void)
{
    struct hes_power_poll out;
    for(unsigned test=0;test<=5;test++){
        setup(test,&out);
        if(test==4){
            for(unsigned i=0;i<1515;i++)(void)step(&out);
            assert(!gauge_count && hold_intent && !close_count);
            hold_intent=false;push(14,remote_cid,23,NULL,0);
        }
        until_sample(&out);
        assert(scalar_count==10 && !close_count && hes_soccp_is_up());
        assert(out.valid==(1U<<HES_POWER_FIELDS)-1);
        assert(out.gauge_valid==(test==1 || test==5));
        if(test==1)assert(aux_count==1 && out.gauge.capacity_hundredths==5000);
        if(test==0)assert(!gauge_count);
        if(test==3){
            packet(1,9,late,532,0);(void)step(&out);
            now+=10000;until_sample(&out);
            assert(!out.gauge_valid && gauge_count==1 && !close_count);
            push(3,remote_cid,0,NULL,0);
            assert(step(&out)==HES_SOCCP_LOST);
            /* Real CLOSE/OPEN epoch re-enables the optional query. */
            scenario=1;open_peer(8,&out);now+=1001;until_sample(&out);
            assert(out.gauge_valid && gauge_count==2);
        }
        if(test==2){
            now+=10000;until_sample(&out);
            assert(out.gauge_valid && gauge_count==2 && !close_count);
        }
        assert(hes_soccp_set_client(0,NULL,NULL,NULL));
    }
}
int main(void)
{
    codec();transport();
    puts("Honor gauge: independent 532-byte codec, shared FIFO/UCSI, timeout, late-reply and reconnect checks passed");
    return 0;
}
