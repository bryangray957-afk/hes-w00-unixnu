#include "HesFastrpcProto.h"
#include "QcomFastrpcListener.h"
#include <cassert>
#include <cstdio>

static_assert(sizeof(QcomFastrpcMsg)==40);
static_assert(sizeof(QcomFastrpcInvokeRsp)==12);
static constexpr uint64_t page=0xafd20000ull,heap=0xafd30000ull,tag=3ull<<56;
alignas(4096) static uint8_t meta[4096],storage[FLIS_HEAP_MIN_BYTES];
static QcomFastrpcListener listener{};
static HesRpcSerial serial;

static void check(QcomFastrpcMsg& m,unsigned pd,uint64_t pa){
    assert(m.addr==(tag|pa) && m.size==4096 && (m.ctx&3)==pd);
    serial.prepare(m);
    const uint64_t token=m.ctx;
    assert((token&0xffff)==(0x100|pd));
    assert(!serial.receive(token));
    serial.prepare(m); // retry after a full channel
    assert(m.ctx==token);
    serial.sent(m);
    assert(!serial.receive(token^0x10000) && !serial.receive(token^2));
    QcomFastrpcInvokeRsp rsp{token,-12};
    auto *wire=reinterpret_cast<const uint8_t *>(&rsp);
    uint64_t rx=0;
    int32_t rv=0;
    assert(qcom_fastrpc_parse_rsp(wire,sizeof rsp-1,&rx,&rv)<0);
    assert(!qcom_fastrpc_parse_rsp(wire,sizeof rsp,&rx,&rv) && rv==-12);
    assert(serial.receive(rx) && !serial.receive(rx));
}
static const QcomFastrpcPhyPage *pages(uint8_t *base,unsigned count){
    return reinterpret_cast<QcomFastrpcPhyPage *>(base+count*24);
}
int main(){
    QcomFastrpcMsg m{};
    assert(!qcom_fastrpc_build_attach_pd(meta,page,1,100,0,&m));
    check(m,0,page);
    assert(qcom_fastrpc_build_attach_sns(meta,page+1,4,103,&m)<0);
    assert(!qcom_fastrpc_build_attach_sns(meta,page,4,103,&m));
    check(m,2,page);
    assert(m.handle==1 && m.sc==0x10000 && pages(meta,1)[0].addr==m.addr);
    uint32_t off;
    assert(!qcom_fastrpc_build_remotectl_open(meta,page,7,103,2,"adsp_default_listener",&off,&m));
    check(m,2,page);
    for(unsigned i=0;i<4;i++)assert(pages(meta,4)[i].addr==m.addr);
    assert(!qcom_fastrpc_build_invoke0(meta,page,8,103,2,3,0,&m));
    check(m,2,page);
    assert(!qcom_flis_build_next2(&listener,storage,heap,103,2,0,0,128,&m));
    check(m,2,heap+FLIS_META_OFF);
    auto *p=pages(storage+FLIS_META_OFF,4);
    assert(p[0].addr==m.addr && p[2].addr==m.addr);
    assert(p[1].addr==(tag|(heap+FLIS_PREV_OFF)) && p[3].addr==(tag|(heap+FLIS_IN_OFF)));
    serial.seq=UINT32_MAX;
    check(m,2,heap+FLIS_META_OFF);
    assert(serial.seq==1);
    puts("HES ADSP 56-bit IOVA, listener buffers and reply matching OK");
}
