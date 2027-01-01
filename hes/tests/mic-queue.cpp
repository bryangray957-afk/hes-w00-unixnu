// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "HesMicQueue.h"
#include <cassert>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <algorithm>
using namespace hes::mic;
static HesMicRing ring;
static ArAnswer answer(uint32_t t,unsigned slot){
    ArAnswer r{};
    r.opcode=AR_OP_READ_DONE;r.kind=ArReadDone;r.token=tag|t;
    r.src_domain=GPR_DOMAIN_ADSP;r.dst_domain=GPR_DOMAIN_APPS;
    r.src_port=AR_IID_CAP_SHMEM;r.dst_port=port;
    r.handle=7;r.address=pa+slot*bytes;r.data_bytes=bytes;
    return r;
}
int main(){
    Reads q{};
    auto a=answer(1,0),b=answer(2,1),c=answer(3,2);
    assert(isCapture(a));
    auto prm=a;prm.dst_port=AR_PRM_IID;assert(isCapture(prm));
    prm.token=1;assert(!isCapture(prm));
    prm.dst_port=0x2001;prm.token=tag;assert(!isCapture(prm));
    assert(!q.submit(1) && q.submit(a.token) && !q.submit(a.token));
    assert(q.submit(b.token) && q.submit(c.token) && !q.submit(tag|4));
    for(int i=0;i<14;i++){
        auto r=a;
        switch(i){
        case 0:r.kind=ArWriteDone;break;
        case 1:r.opcode=AR_OP_WRITE_DONE;break;
        case 2:r.src_domain=GPR_DOMAIN_APPS;break;
        case 3:r.dst_domain=GPR_DOMAIN_ADSP;break;
        case 4:r.src_port++;break;
        case 5:r.dst_port++;break;
        case 6:r.token+=90;break;
        case 7:r.address+=bytes;break;
        case 8:r.handle++;break;
        case 9:r.offset=2;break;
        case 10:r.offset=0xfffffffe;break;
        case 11:r.data_bytes--;break;
        case 12:r.status=1;break;
        case 13:r.data_bytes=0;break;
        }
        assert(q.claim(r,pa,7)==(i<7?0:-1));
    }
    uint32_t off=0,n=0;
    b.offset=16;b.data_bytes=64;
    assert(q.claim(b,pa,7)==1 && q.claim(b,pa,7)==0 && !q.pop(off,n));
    assert(q.claim(a,pa,7)==1 && q.pop(off,n) && off==0 && n==HesMicPeriod);
    assert(q.pop(off,n) && off==bytes+16 && n==32);
    assert(q.claim(c,pa,7)==1 && q.pop(off,n) && off==bytes*2 && !q.pop(off,n));
    for(uint32_t i=4;i<25000;i++){
        auto r=answer(i,(i-1)%HesMicSlots);
        assert(q.submit(r.token) && q.claim(a,pa,7)==0 && q.claim(r,pa,7)==1);
        assert(q.pop(off,n) && off+n*2<=65536 && n==HesMicPeriod);
    }

    hes_mic_reset(&ring,17);
    int16_t samples[HesMicPeriod]={};
    float output[256]={};
    const uint64_t t0=100000,u=400;
    for(int j=0;j<HesMicPeriod;j++)samples[j]=int16_t(j*16-30000);
    assert(!hes_mic_publish(&ring,16,t0,samples,3) && !hes_mic_publish(&ring,17,t0,samples,HesMicPeriod+1));
    assert(hes_mic_publish(&ring,17,t0,samples,HesMicPeriod));
    assert(hes_mic_read(&ring,17,t0-u,u,1,output,4) && output[0]==0 && output[1]==samples[0]/32768.0f);
    assert(hes_mic_read(&ring,17,t0,u,4,output,4) && output[0]==-1);
    assert(!hes_mic_read(&ring,16,t0,u,1,output,4) && output[0]==0);
    assert(!hes_mic_read(&ring,17,t0,NAN,1,output,4));
    for(unsigned j=1;j<33;j++)assert(hes_mic_publish(&ring,17,t0,samples,HesMicPeriod));
    assert(!hes_mic_read(&ring,17,t0,u,1,output,256));
    const auto stop=t0+HesMicPeriod*33*u;
    assert(hes_mic_read(&ring,17,stop-128*u,u,1,output,256));
    for(int i=0;i<256;i++)assert(output[i]==(i<128?samples[HesMicPeriod-128+i]/32768.0f:0));
    ++ring.seq;
    assert(!hes_mic_read(&ring,17,stop-128*u,u,1,output,256));
    for(auto f:output)assert(f==0);
    ++ring.seq;
    hes_mic_reset(&ring,0);
    for(auto v:ring.samples)assert(v==0);
    assert(!ring.firstHost && !ring.written && !ring.epoch);
    assert(!hes_mic_publish(&ring,0,t0,samples,128));
    puts("HES ADC1 queue identities, DMA bounds, wrap, stale sessions, seqlock and stop erasure OK");
}
