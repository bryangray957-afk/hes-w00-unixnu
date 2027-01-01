// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HesMotionWire.h"
#include "HesRgbAbi.h"

// HES-W00 .117. No PMIC or I2C writes here. The SEE device controls
// rail votes and runs each effect without an AP timer for every frame.
namespace hes { namespace rgb {
constexpr uint32_t port=0x4012, first=1000, application=10, minPeriod=33;
constexpr char name[]="honor_rgb_light", registryName[]="registry";
enum class Op:uint8_t { None, Registry, Lookup, List, State, Effects };
// .117 creates two independent discovery clients before opening the
// lamp client. A late registry response must never satisfy a lamp request.
constexpr uint32_t endpoint(Op op){
    return op==Op::Registry?port+1:op==Op::Lookup?port+2:port;
}
constexpr bool discovery(Op op){return op==Op::Registry || op==Op::Lookup;}
constexpr uint32_t StateId=0x515,ListId=0x516,ResultId=0x517,EffectsId=0x518;
struct Action {
    Op op;
    QshSuid id;
    HesRgbRequest effect;
    unsigned zone;
    uint16_t txn;
    bool includeNonDefault=false;
};
constexpr unsigned duration=60*minPeriod;
inline uint64_t argb(uint32_t color){
    // The HAL takes an Android int32 color. Its protobuf uses sign-extended
    // int32 varints, not zigzag or a four-byte fixed field.
    return color?(0xffffffffff000000ULL|color):0;
}
inline size_t state(const HesRgbRequest &r,unsigned zone,uint8_t *p,size_t n){
    if(!p || !hes_rgb_valid(&r) || r.mode>HesRgbSolid || zone>=HesRgbZones ||
       !(r.mask&(1u<<zone)))return 0;
    qshpb_writer w;
    qshpb_writer_init(&w,p,n);
    qshpb_put_uint64(&w,1,first+zone);
    qshpb_put_uint64(&w,2,argb(r.rgb));
    for(unsigned i=3;i<=6;i++)qshpb_put_uint64(&w,i,0);
    return w.err?0:w.pos;
}
inline size_t effects(const HesRgbRequest &r,uint8_t *p,size_t n){
    if(!p || !hes_rgb_valid(&r) || r.mode<HesRgbPulse)return 0;
    qshpb_writer w;
    qshpb_writer_init(&w,p,n);
    const uint32_t wheel[]={0xe03848,0xf58a2c,0xe0d036,0x36d980,0x3694ed,0x9e54e4};
    for(unsigned zone=0;zone<HesRgbZones;zone++){
        if(!(r.mask&(1u<<zone)))continue;
        size_t begin=0;
        if(qshpb_submsg_begin(&w,1,&begin))return 0;
        qshpb_put_uint64(&w,1,first+zone);
        // Two non-packed, equally sized int32 vectors of colors and frame
        // indices. Close each cycle at frame 60 with the initial color.
        if(r.mode==HesRgbPulse){
            for(unsigned i=0;i<3;i++)qshpb_put_uint64(&w,2,i==1?argb(r.rgb):0);
            for(unsigned i=0;i<3;i++)qshpb_put_uint64(&w,3,30*i);
        }else{
            for(unsigned i=0;i<=6;i++){
                uint32_t color=r.mode==HesRgbWave?(i%6==zone?r.rgb:0):wheel[(zone+i)%6];
                qshpb_put_uint64(&w,2,argb(color));
            }
            for(unsigned i=0;i<=6;i++)qshpb_put_uint64(&w,3,10*i);
        }
        qshpb_put_uint64(&w,4,r.loops);
        qshpb_put_uint64(&w,5,1); // preemptive
        qshpb_put_uint64(&w,6,minPeriod);
        qshpb_put_uint64(&w,7,1); // linear
        if(qshpb_submsg_end(&w,begin))return 0;
    }
    return w.err?0:w.pos;
}
struct Packet {
    uint8_t wire[1024],pb[1000],msg[920];
    size_t encode(const Action &a){
        if(!a.txn)return 0;
        size_t n=0;
        if(discovery(a.op)){
            // .117 libqsh suid_lookup::request_suid requests *updates*
            // and default_only. A sensor can appear after an empty reply.
            qshpb_writer w;
            qshpb_writer_init(&w,msg,sizeof msg);
            const auto kind=a.op==Op::Registry?registryName:name;
            qshpb_put_bytes(&w,1,reinterpret_cast<const uint8_t *>(kind),strlen(kind));
            qshpb_put_bool(&w,2,1);
            // The HES QRD default list includes accelerometer and gyroscope,
            // but has no honor_rgb_light entry. Keep the stock subscription
            // first. Only expand a named lookup that received an empty list.
            qshpb_put_bool(&w,3,a.op==Op::Lookup && a.includeNonDefault?0:1);
            if(w.err)return 0;
            n=qsh_pb_encode_client_req_ex(pb,sizeof pb,motion::lookup,QSH_MSGID_SUID_REQ,
                                         1,0,msg,w.pos);
        }else{
            if(!motion::valid(a.id))return 0;
            uint32_t tag=0;
            if(a.op==Op::List)tag=ListId;
            if(a.op==Op::State){tag=StateId;n=state(a.effect,a.zone,msg,sizeof msg);}
            if(a.op==Op::Effects){tag=EffectsId;n=effects(a.effect,msg,sizeof msg);}
            if(!tag || (!n && tag!=ListId))return 0;
            // .117 stores zero at +0x28 and one at +0x2c. Its protobuf
            // serializer emits +0x2c first, then +0x28, in both clients.
            n=qsh_pb_encode_client_req_ex(pb,sizeof pb,a.id,tag,1,0,msg,n);
        }
        return n?qsh_qmi_encode_sns_req(wire,sizeof wire,a.txn,pb,uint16_t(n)):0;
    }
};
struct Candidates {
    static constexpr unsigned capacity=8;
    QshSuid values[capacity]{};
    unsigned count=0;
    bool add(QshSuid id){
        if(!id.low && !id.high)return true;
        if(!motion::valid(id))return false;
        for(unsigned i=0;i<count;i++)if(motion::same(values[i],id))return true;
        if(count==capacity)return false;
        values[count++]=id;
        return true;
    }
};
struct Reply {
    QshSuid src,found;
    uint16_t txn;
    unsigned mask;
    bool error,list,registry,lookup;
    sns::Completion result;
    uint32_t eventError;
    Candidates candidates;
};
inline bool inventory(const uint8_t *data,size_t n,unsigned &mask){
    if(!data || !n || n>1024)return false;
    qshpb_reader r;
    qshpb_reader_init(&r,data,n);
    uint32_t f=0,w=0,res=0,count=0;
    int rc;
    while((rc=qshpb_next_field(&r,&f,&w))==QSHPB_OK){
        qshpb_reader light;
        if(f!=1){if(!f || qshpb_skip(&r,w))return false;continue;}
        if(++count>32 || qshpb_get_submsg(&r,w,&light))return false;
        uint32_t values[4]={},seen=0;
        while((rc=qshpb_next_field(&light,&f,&w))==QSHPB_OK){
            uint64_t value=0;
            if(f>4){if(qshpb_skip(&light,w))return false;continue;}
            if(!f || (seen&(1u<<f)) || qshpb_get_uint64(&light,w,&value) ||
               value>0x7fffffff)return false;
            seen|=1u<<f;
            values[f-1]=uint32_t(value);
        }
        // The first zone can omit proto3 ordinal=0. A missing ordinal
        // for any other zone still fails the identity check below.
        if(rc!=QSHPB_END || (seen&10)!=10)return false;
        if(values[0]<first || values[0]>=first+HesRgbZones)continue;
        const unsigned zone=values[0]-first;
        if(values[1]!=zone || values[2]!=application || values[3]>minPeriod || (res&(1u<<zone)))return false;
        res|=1u<<zone;
    }
    if(rc!=QSHPB_END || !count)return false;
    mask=res;
    return true;
}
// The .117 client subscribes to changes. Empty SUID updates before
// registration and a batch ending with a usable SUID are both legal.
inline bool typeName(const uint8_t *p,size_t n,const char *want){
    size_t bytes=strlen(want);
    return (n==bytes || (n==bytes+1 && !p[bytes])) && !memcmp(p,want,bytes);
}
inline bool lookupEvent(const uint8_t *p,size_t n,bool &registry,Candidates &found){
    qshpb_reader r;
    qshpb_reader_init(&r,p,n);
    uint32_t f,w;
    bool named=false;
    found={};
    int rc;
    while((rc=qshpb_next_field(&r,&f,&w))==QSHPB_OK){
        if(f==1){
            const uint8_t *text=nullptr;
            size_t bytes=0;
            if(named || qshpb_get_bytes(&r,w,&text,&bytes))return false;
            registry=typeName(text,bytes,registryName);
            if(!registry && !typeName(text,bytes,name))return false;
            named=true;
        }else if(f==2){
            qshpb_reader sub;
            QshSuid id{};
            if(qshpb_get_submsg(&r,w,&sub) || qsh_pb_parse_suid_msg(&sub,&id))return false;
            if(!found.add(id))return false;
        }else if(qshpb_skip(&r,w))return false;
    }
    return rc==QSHPB_END && named;
}
inline bool decode(const uint8_t *p,size_t n,Reply &out){
    if(!p || n<7 || n>8192 || size_t(qsh_rd16(p+5))+7!=n)return false;
    Reply r{};
    if(p[0]==QSH_QMI_TYPE_RESP){
        if(!(r.txn=qsh_rd16(p+1)) || !sns::decode(p,n,r.result))return false;
        r.error=r.result.failed();
    }else{
        const uint8_t *pb=nullptr;
        size_t bytes=0;
        if(qsh_qmi_extract_ind_pb(p,n,nullptr,&pb,&bytes) || !bytes)return false;
        qshpb_reader reader;
        qshpb_reader_init(&reader,pb,bytes);
        uint32_t f,w;
        int rc;
        bool source=false;
        unsigned count=0;
        while((rc=qshpb_next_field(&reader,&f,&w))==QSHPB_OK){
            if(f==1){
                qshpb_reader id;
                if(source || qshpb_get_submsg(&reader,w,&id) || qsh_pb_parse_suid_msg(&id,&r.src))return false;
                source=true;
            }else if(f==2){
                qshpb_reader e;
                if(++count>32 || qshpb_get_submsg(&reader,w,&e))return false;
                const uint8_t *data=nullptr;
                size_t len=0;
                uint32_t code=0;
                while((rc=qshpb_next_field(&e,&f,&w))==QSHPB_OK){
                    if(f==1){if(code || qshpb_get_fixed32(&e,w,&code) || !code)return false;}
                    else if(f==3){if(data || qshpb_get_bytes(&e,w,&data,&len))return false;}
                    else if(qshpb_skip(&e,w))return false;
                }
                if(rc!=QSHPB_END || !code)return false;
                if(code==QSH_MSGID_SUID_EVENT){
                    bool registry=false;
                    if(!data || !len || !lookupEvent(data,len,registry,r.candidates) ||
                       (r.lookup && r.registry!=registry))return false;
                    r.lookup=true;
                    r.registry=registry;
                    r.found=r.candidates.values[0]; // Most recent complete update in this batch.
                }else if(code==sns::errorEvent){
                    uint32_t status=0;
                    if(!sns::errorCode(data,len,status))return false;
                    if(status){r.eventError=status;r.error=true;}
                }else if(code==ResultId || code==ListId){
                    unsigned mask=0;
                    if(!inventory(data,len,mask) || (r.list && r.mask!=mask))r.error=true;
                    r.list=true;
                    r.mask=mask;
                } // Other framed events (ATTR, FLUSH, .117 0x519) have
                  // no effect on discovery or the lifetime of a command.
            }else if(qshpb_skip(&reader,w))return false;
        }
        if(rc!=QSHPB_END || !source || !count)return false;
        if(r.lookup || motion::same(r.src,motion::lookup)){
            if(!motion::same(r.src,motion::lookup) || r.list || r.error)return false;
        }else if(!motion::valid(r.src))return false;
    }
    out=r;return true;
}
}}
