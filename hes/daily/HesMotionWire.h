#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "HesSensorReply.h"

// .117 routes BMI3x0 through sensor_pd. The registry already has the board's
// {-x, -y, +z} orientation. Never reapply it or rotate the desktop here.
namespace hes { namespace motion {
enum Kind : unsigned { Accel, Gyro, Mag, Count };
enum class Op : uint8_t { None, Lookup, Start, Stop };
constexpr uint32_t basePort=0x4010;
constexpr uint32_t magPort=0x4015u;
constexpr uint32_t portOf(unsigned kind){
    return kind==Accel ? basePort : kind==Gyro ? basePort+1u : magPort;
}
constexpr unsigned kindOfPort(uint32_t port){
    return port==basePort ? Accel : port==basePort+1u ? Gyro : port==magPort ? Mag : Count;
}
constexpr QshSuid lookup={QSH_SUID_LOOKUP_LOW,QSH_SUID_LOOKUP_HIGH};
constexpr bool same(QshSuid a,QshSuid b){return a.low==b.low && a.high==b.high;}
constexpr bool valid(QshSuid a){return (a.low || a.high) && !same(a,lookup);}
inline const char *name(unsigned kind){return kind==Accel?"accel":kind==Gyro?"gyro":"mag";}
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
    if(kind>=Count || e>(kind==Mag?140u:135u))return false;
    if(e<95){out=0;return true;}
    const uint64_t scale=kind==Accel?6682812u:kind==Gyro?3754936206u:65536000u;
    const unsigned shift=166-e;
    const uint64_t sig=(bits&0x7fffffu)|0x800000u;
    const uint64_t v=shift>=64?0:(sig*scale+(uint64_t(1)<<(shift-1)))>>shift;
    if(v>(kind==Accel?32000u:kind==Gyro?4096000u:10000000u))return false;
    out=(bits>>31)?-int32_t(v):int32_t(v);
    return true;
}
inline size_t encode(unsigned kind,Op op,QshSuid id,unsigned us,uint16_t txn,uint8_t *out,size_t cap){
    if(kind>=Count || !txn || !out)return 0;
    uint8_t pb[128];
    size_t count=0;
    if(op==Op::Lookup){
        // Match .117 libqsh: ask for updates from the named default
        // sensor. An empty first answer is common while SEE is loading.
        uint8_t inner[48];qshpb_writer w;
        qshpb_writer_init(&w,inner,sizeof inner);
        qshpb_put_bytes(&w,1,reinterpret_cast<const uint8_t *>(name(kind)),strlen(name(kind)));
        qshpb_put_bool(&w,2,1);
        qshpb_put_bool(&w,3,1);
        if(w.err)return 0;
        count=qsh_pb_encode_client_req_ex(pb,sizeof pb,lookup,QSH_MSGID_SUID_REQ,
             QSH_CLIENT_PROC_APSS,QSH_DELIVERY_WAKEUP,inner,w.pos);
    }else if(valid(id)){
        if(op==Op::Start && us && us==interval(us))
            count=qsh_pb_encode_sensor_cfg_ex(pb,sizeof pb,id,rateBits(us),
                  QSH_CLIENT_PROC_APSS,QSH_DELIVERY_WAKEUP);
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
    // .117 sensors.qsh.so reads indices 0..2 for both physical sensors.
    // The protobuf field is repeated. It may span packed/unpacked runs
    // inside ONE event. Never carry a partial vector across events.
    const auto value=[&](uint32_t bits){
        if(n<3){
            if(!axis(kind,bits,s.v[n]))return false;
        }else if(((bits>>23)&255u)==255)return false;
        ++n;
        return true;
    };
    while((rc=qshpb_next_field(&r,&f,&w))==QSHPB_OK){
        if(f==1 && w==QSHPB_WT_LEN){
            const uint8_t *b=nullptr;
            size_t bytes=0;
            if(qshpb_get_bytes(&r,w,&b,&bytes)!=QSHPB_OK || bytes%4)return false;
            for(size_t off=0;off<bytes;off+=4)if(!value(qsh_rd32(b+off)))return false;
        }else if(f==1 && w==QSHPB_WT_I32){
            uint32_t v=0;
            if(qshpb_get_fixed32(&r,w,&v)!=QSHPB_OK || !value(v))return false;
        }else if(f==1 || qshpb_skip(&r,w)!=QSHPB_OK)return false;
    }
    if(n<3 || rc!=QSHPB_END)return false;
    out=s;
    return true;
}
struct Message {
    QshSuid src,found;
    Sample sample;
    uint16_t response;
    bool fault,ready,empty;
    unsigned notices,configs,code;
};
enum class Reject : unsigned { Envelope, Response, Event, Vector, Discovery, Source, Count };
// QSH can batch several events. Decode each vector independently and retain
// the most recent full sample. Never stitch X/Y from one to Z from another.
inline bool decode(unsigned kind,const uint8_t *qmi,size_t length,Message &message,Reject *why=nullptr){
    if(why)*why=Reject::Envelope;
    if(kind>=Count || !qmi || length<7 || size_t(7)+qsh_rd16(qmi+5)!=length || length>sns::wireLimit)return false;
    Message m{};
    if(qmi[0]==QSH_QMI_TYPE_RESP){
        if(why)*why=Reject::Response;
        sns::Completion result{};
        if(!sns::decode(qmi,length,result) || !(m.response=qsh_rd16(qmi+1)))return false;
        m.fault=result.failed();
        m.code=result.transport?result.transport:result.service;
    }else{
        const uint8_t *pb=nullptr;
        size_t bytes=0;
        if(!sns::report(qmi,length,pb,bytes))return false;
        if(why)*why=Reject::Event;
        qshpb_reader r;
        qshpb_reader_init(&r,pb,bytes);
        uint32_t f=0,w=0;
        int rc;
        bool haveSource=false;
        // .117 libsnsapi enums at 0x254430 and 0x2555b8 both use 768.
        // The source SUID may occur after all events in the protobuf.
        const uint8_t *ambiguous=nullptr;
        size_t ambiguousLength=0;
        unsigned shared=0;
        unsigned events=0;
        while((rc=qshpb_next_field(&r,&f,&w))==QSHPB_OK){
            if(f==1 && w==QSHPB_WT_LEN){
                qshpb_reader source;
                if(haveSource || qshpb_get_submsg(&r,w,&source)!=QSHPB_OK ||
                    qsh_pb_parse_suid_msg(&source,&m.src)!=0)return false;
                haveSource=true;
            }else if(f==2 && w==QSHPB_WT_LEN){
                qshpb_reader event;
                // Even an empty event needs its wrapper and a fixed32 ID.
                // The QRTR intent size bounds a whole jumbo report. At
                // 100 Hz a legitimate batch can easily exceed 32 events.
                if(++events>bytes/7 || qshpb_get_submsg(&r,w,&event)!=QSHPB_OK)return false;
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
                if(rc!=QSHPB_END || !msg)return false;
                if(msg==QSH_MSGID_STD_SENSOR_EVENT){
                    if(!vector(kind,b,size,m.sample)){
                        if(why)*why=Reject::Vector;
                        return false;
                    }
                    m.ready=true;
                }else if(msg==QSH_MSGID_SUID_EVENT){
                    if(!b || !size)return false;
                    ++shared;ambiguous=b;ambiguousLength=size;
                }else if(msg==sns::errorEvent){
                    unsigned code=0;
                    if(!sns::errorCode(b,size,code))return false;
                    if(code){m.code=code;m.fault=true;}
                    else ++m.notices;
                }else ++m.notices; // A framed OEM event does not cancel adjacent vectors.
            }else if(qshpb_skip(&r,w)!=QSHPB_OK)return false;
        }
        if(!haveSource || !events || rc!=QSHPB_END)return false;
        if(same(lookup,m.src)){
            if(why)*why=Reject::Discovery;
            if(shared!=1 || events!=1)return false;
            qshpb_reader id;
            qshpb_reader_init(&id,ambiguous,ambiguousLength);
            bool named=false;
            while((rc=qshpb_next_field(&id,&f,&w))==QSHPB_OK){
                if(f==1){
                    const uint8_t *bytes=nullptr;
                    size_t n=0;
                    if(named || qshpb_get_bytes(&id,w,&bytes,&n))return false;
                    if(n && bytes[n-1]==0)--n;
                    if(n!=strlen(name(kind)) || memcmp(bytes,name(kind),n))return false;
                    named=true;
                }else if(f==2){
                    qshpb_reader source;
                    QshSuid value{};
                    if(qshpb_get_submsg(&id,w,&source) || qsh_pb_parse_suid_msg(&source,&value) ||
                       !valid(value) || (valid(m.found) && !same(m.found,value)))return false;
                    m.found=value;
                }else if(qshpb_skip(&id,w))return false;
            }
            if(!named || rc!=QSHPB_END)return false;
            m.empty=!valid(m.found);
        }else{
            if(why)*why=Reject::Source;
            if(!valid(m.src))return false;
            m.configs=shared;
            if(m.fault)m.ready=false;
        }
    }
    if(why)*why=Reject::Count;
    message=m;
    return true;
}
}}
