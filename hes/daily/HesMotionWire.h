#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "HesSensorReply.h"

// .117 routes BMI3x0 through sensor_pd. The registry already has the board's
// {-x, -y, +z} orientation. Never reapply it or rotate the desktop here.
namespace hes { namespace motion {
enum Kind : unsigned { Accel, Gyro, Count };
enum class Op : uint8_t { None, Lookup, Start, Stop };
constexpr uint32_t basePort=0x4010;
constexpr QshSuid lookup={QSH_SUID_LOOKUP_LOW,QSH_SUID_LOOKUP_HIGH};
constexpr bool same(QshSuid a,QshSuid b){return a.low==b.low && a.high==b.high;}
constexpr bool valid(QshSuid a){return (a.low || a.high) && !same(a,lookup);}
inline const char *name(unsigned kind){return kind==Accel?"accel":"gyro";}
struct Sample {int32_t v[3];};
static_assert(sizeof(Sample)==12,"BMI HID input length");
// IOHIDSensorPropertyReportInterval is expressed in microseconds.
// Default to no stream. Clamp the active rate to 20..100 Hz and round
// a request up to a supported rate. The HID client can always shut it off.
constexpr unsigned interval(unsigned us){
    return !us ? 0 : (us<20000 ? 10000 : (us<50000 ? 20000 : 50000));
}
constexpr uint32_t rateBits(unsigned us){
    return us==10000?0x42c80000u : (us==20000?0x42480000u : 0x41a00000u);
}
// QSH sends binary32 acceleration in m/s² and angular velocity in rad/s.
// Use integer scalers in Q16, and round once to mg or milli-degrees/s.
// Do not use FP/SIMD state on an ADSP callback or publish NaNs as motion.
inline bool axis(unsigned kind,uint32_t bits,int32_t &out){
    const unsigned e=(bits>>23)&255u;
    if(kind>=Count || e>135)return false;
    if(e<95){out=0;return true;}
    const uint64_t scale=kind==Accel?6682812u:3754936206u;
    const unsigned shift=166-e;
    const uint64_t sig=(bits&0x7fffffu)|0x800000u;
    const uint64_t v=shift>=64?0:(sig*scale+(uint64_t(1)<<(shift-1)))>>shift;
    if(v>(kind==Accel?32000u:4096000u))return false;
    out=(bits>>31)?-int32_t(v):int32_t(v);
    return true;
}
inline size_t encode(unsigned kind,Op op,QshSuid id,unsigned us,uint16_t txn,uint8_t *out,size_t cap){
    if(kind>=Count || !txn || !out)return 0;
    uint8_t pb[128];
    size_t count=0;
    if(op==Op::Lookup){
        count=qsh_pb_encode_suid_lookup_ex(pb,sizeof pb,name(kind),1,
             QSH_CLIENT_PROC_APSS,QSH_DELIVERY_NO_WAKEUP);
    }else if(valid(id)){
        if(op==Op::Start && us && us==interval(us))
            count=qsh_pb_encode_sensor_cfg_ex(pb,sizeof pb,id,rateBits(us),
                  QSH_CLIENT_PROC_APSS,QSH_DELIVERY_NO_WAKEUP);
        if(op==Op::Stop)
            count=qsh_pb_encode_client_req_ex(pb,sizeof pb,id,QSH_MSGID_CLIENT_DISABLE_REQ,
                  QSH_CLIENT_PROC_APSS,QSH_DELIVERY_NO_WAKEUP,nullptr,0);
    }
    return count?qsh_qmi_encode_sns_req(out,cap,txn,pb,uint16_t(count)):0;
}
inline bool vector(unsigned kind,const uint8_t *payload,size_t length,Sample &out){
    if(!payload || !length || length>128 || kind>=Count)return false;
    qshpb_reader r;
    qshpb_reader_init(&r,payload,length);
    unsigned n=0;
    uint32_t f=0,w=0;
    int rc;
    Sample s{};
    while((rc=qshpb_next_field(&r,&f,&w))==QSHPB_OK){
        if(f==1 && w==QSHPB_WT_LEN){
            const uint8_t *b=nullptr;
            size_t bytes=0;
            if(qshpb_get_bytes(&r,w,&b,&bytes)!=QSHPB_OK || n || bytes!=12)return false;
            for(;n<3;++n)if(!axis(kind,qsh_rd32(b+4*n),s.v[n]))return false;
        }else if(f==1 && w==QSHPB_WT_I32){
            uint32_t v=0;
            if(n>=3 || qshpb_get_fixed32(&r,w,&v)!=QSHPB_OK || !axis(kind,v,s.v[n]))return false;
            n++;
        }else if(f==1 || qshpb_skip(&r,w)!=QSHPB_OK)return false;
    }
    if(n!=3 || rc!=QSHPB_END)return false;
    out=s;
    return true;
}
struct Message {
    QshSuid src,found;
    Sample sample;
    uint16_t response;
    bool fault,ready;
};
// QSH can batch several events. Decode each vector independently and retain
// the most recent full sample. Never stitch X/Y from one to Z from another.
inline bool decode(unsigned kind,const uint8_t *qmi,size_t length,Message &message){
    if(kind>=Count || !qmi || length<7 || size_t(7)+qsh_rd16(qmi+5)!=length || length>8192)return false;
    Message m{};
    if(qmi[0]==QSH_QMI_TYPE_RESP){
        sns::Completion result{};
        if(!sns::decode(qmi,length,result) || !(m.response=qsh_rd16(qmi+1)))return false;
        m.fault=result.failed();
    }else{
        const uint8_t *pb=nullptr;
        size_t bytes=0;
        if(qsh_qmi_extract_ind_pb(qmi,length,nullptr,&pb,&bytes) || !bytes)return false;
        qshpb_reader r;
        qshpb_reader_init(&r,pb,bytes);
        uint32_t f=0,w=0;
        int rc;
        bool haveSource=false,gotLookup=false;
        unsigned events=0;
        while((rc=qshpb_next_field(&r,&f,&w))==QSHPB_OK){
            if(f==1 && w==QSHPB_WT_LEN){
                qshpb_reader source;
                if(haveSource || qshpb_get_submsg(&r,w,&source)!=QSHPB_OK ||
                    qsh_pb_parse_suid_msg(&source,&m.src)!=0)return false;
                haveSource=true;
            }else if(f==2 && w==QSHPB_WT_LEN){
                qshpb_reader event;
                if(++events>32 || qshpb_get_submsg(&r,w,&event)!=QSHPB_OK)return false;
                uint32_t ef=0,ew=0,msg=0;
                const uint8_t *b=nullptr;
                size_t size=0;
                while((rc=qshpb_next_field(&event,&ef,&ew))==QSHPB_OK){
                    if(ef==1 && ew==QSHPB_WT_I32){
                        if(msg || qshpb_get_fixed32(&event,ew,&msg)!=QSHPB_OK)return false;
                    }else if(ef==3 && ew==QSHPB_WT_LEN){
                        if(b || qshpb_get_bytes(&event,ew,&b,&size)!=QSHPB_OK)return false;
                    }else if(qshpb_skip(&event,ew)!=QSHPB_OK)return false;
                }
                if(rc!=QSHPB_END)return false;
                if(msg==QSH_MSGID_STD_SENSOR_EVENT){
                    if(gotLookup || !vector(kind,b,size,m.sample))return false;
                    m.ready=true;
                }else if(msg==QSH_MSGID_SUID_EVENT){
                    if(m.ready || gotLookup)return false;
                    gotLookup=true;
                }
            }else if(qshpb_skip(&r,w)!=QSHPB_OK)return false;
        }
        if(!haveSource || rc!=QSHPB_END)return false;
        if(gotLookup){
            QshEventParsed e{};
            if(!same(lookup,m.src) || events!=1 || qsh_pb_parse_client_event(pb,bytes,&e) ||
                !e.has_suid_resp || !valid(e.found_suid) || strcmp(e.suid_data_type,name(kind)))return false;
            m.found=e.found_suid;
        }else if(!m.ready || !valid(m.src))return false;
    }
    message=m;
    return true;
}
}}
