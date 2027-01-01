// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "QcomQshAls.h"
#include "HesQshIntents.h"

// HES .117 libsnsapi.so, SNS_CLIENT_SVC IDL 0x0020 response. The standard
// QMI result is followed by optional client id (0x10 u64) and service
// result (0x11 u32). Keep parsing after QMI success. Never expose an ID.
namespace hes { namespace sns {
// QRTR v1 reserves 32 bytes in every intent. .117 also uses 0x22
// jumbo indications. Accept only a single complete array TLV, including
// its 16-bit element count. Never parse padding or a duplicate payload.
constexpr size_t wireLimit=HES_QRTR_LIMIT-32u;
inline bool report(const uint8_t *p,size_t n,const uint8_t *&pb,size_t &bytes){
    if(!p || n<7 || n>wireLimit || p[0]!=QSH_QMI_TYPE_IND ||
       (qsh_rd16(p+3)!=QSH_SNS_CLIENT_REPORT_IND && qsh_rd16(p+3)!=QSH_SNS_CLIENT_JUMBO_IND) ||
       size_t(qsh_rd16(p+5))+7!=n)return false;
    bool haveClient=false;
    const uint8_t *payload=nullptr;
    size_t amount=0;
    for(size_t pos=7;pos<n;){
        if(n-pos<3)return false;
        const auto tag=p[pos];
        const size_t item=qsh_rd16(p+pos+1);
        pos+=3;
        if(item>n-pos)return false;
        if(tag==1){
            if(haveClient || item!=8)return false;
            haveClient=true;
        }else if(tag==2){
            if(payload || item<=2 || size_t(qsh_rd16(p+pos))+2!=item)return false;
            payload=p+pos+2;amount=item-2;
        }
        pos+=item;
    }
    if(!payload)return false;
    pb=payload;bytes=amount;return true;
}
struct Completion {
    uint32_t transport=0,service=0;
    bool hasService=false;
    bool failed()const{return transport || service;}
};
inline bool decode(const uint8_t *data,size_t count,Completion &out){
    if(!data || count<7 || data[0]!=QSH_QMI_TYPE_RESP ||
       qsh_rd16(data+3)!=QSH_SNS_CLIENT_REQ_MSG ||
       size_t(qsh_rd16(data+5))+7!=count)return false;
    Completion result{};
    bool status=false,identifier=false;
    for(size_t pos=7;pos<count;){
        if(count-pos<3)return false;
        const unsigned tag=data[pos];
        const unsigned n=qsh_rd16(data+pos+1);
        pos+=3;
        if(n>count-pos)return false;
        if(tag==2){
            if(status || n!=4)return false;
            status=true;
            result.transport=(uint32_t(qsh_rd16(data+pos))<<16)|qsh_rd16(data+pos+2);
        }else if(tag==0x10){
            if(identifier || n!=8)return false;
            identifier=true;
        }else if(tag==0x11){
            if(result.hasService || n!=4)return false;
            result.hasService=true;
            result.service=qsh_rd32(data+pos);
        }
        pos+=n;
    }
    if(!status)return false;
    out=result;
    return true;
}
// libsnsapi.so SNS_STD_MSGID_SNS_STD_ERROR_EVENT (0x82). This indication
// is scoped by source SUID and has no transaction number.
constexpr unsigned errorEvent=130;
inline bool errorCode(const uint8_t *data,size_t count,uint32_t &error){
    if(!data || !count)return false;
    qshpb_reader r;
    qshpb_reader_init(&r,data,count);
    uint32_t field=0,wire=0;
    uint64_t value=0;
    bool seen=false;
    int rc;
    while((rc=qshpb_next_field(&r,&field,&wire))==QSHPB_OK){
        if(field==1){
            if(seen || wire!=0 || qshpb_get_uint64(&r,wire,&value) || value>0xffffffffu)return false;
            seen=true;
        }else if(qshpb_skip(&r,wire))return false;
    }
    if(!seen || rc!=QSHPB_END)return false;
    error=uint32_t(value);
    return true;
}
}}
