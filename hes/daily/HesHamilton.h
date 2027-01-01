// HES-W00 WCN7850. H4 completion matching follows Sheng qbt_core.c
// and qbt_linux.c. One GENI FIFO read can contain partial or several events.
#pragma once
#include <stdint.h>
namespace hes {
inline bool validController(const uint8_t *a){
    return a && !(a[0]&1) && (a[0]|a[1]|a[2]) && (a[0]!=2 || a[1] || a[2]);
}
inline bool controllerAddress(const uint8_t *little,uint8_t *out){
    uint8_t a[6];
    for(unsigned i=0;i<6;i++)a[i]=little[5-i];
    if(!validController(a))return false;
    for(unsigned i=0;i<6;i++)out[i]=a[i];
    return true;
}
// Consume whole H4 events even if the FIFO returned a partial event or
// an unrelated notification followed by the completion we need.
struct ControllerReply {
    uint8_t frame[16]={};
    unsigned used=0;
    bool complete=false,fault=false;
    void feed(const uint8_t *data,unsigned n,unsigned opcode,unsigned length){
        if(length<7 || length>sizeof frame){fault=true;return;}
        for(unsigned i=0;i<n && !complete && !fault;i++){
            uint8_t v=data[i];
            if(!used && v!=4)continue;
            if(used<sizeof frame)frame[used]=v;
            if(++used<3 || used<3u+frame[2])continue;
            if(frame[1]==0x10 && used>=4)fault=true;
            if(frame[1]==0x0e && used>=7 && (frame[4]|(unsigned(frame[5])<<8))==opcode){
                fault=frame[6]!=0 || used!=length;
                complete=!fault;
            }
            used=0;
        }
    }
};
struct HamiltonEvents {
    uint8_t head[8]={},lastStatus=0xff;
    unsigned used=0,progress=0;
    bool accepted=false,fault=false;
    void feed(const uint8_t *buf,unsigned count,uint8_t subcommand){
        for(unsigned i=0;i<count;i++){
            uint8_t v=buf[i];
            if(!used && v!=4)continue;
            if(used<sizeof head)head[used]=v;
            ++used;
            if(used<3 || used<3u+head[2])continue;
            if(head[1]==0x10 && used>=4)fault=true;
            if(head[1]==0x0e && used>=8 && head[4]==0 && head[5]==0xfc && head[7]==subcommand){
                lastStatus=head[6];
                if(!lastStatus)accepted=true;
                else ++progress;
            }
            used=0;
        }
    }
};
inline bool hamiltonTlv(const uint8_t *data,unsigned n,bool nvm){
    if(!data || n<28 || data[0]!=(nvm?2:1))return false;
    const unsigned size=data[1]|(unsigned(data[2])<<8)|(unsigned(data[3])<<16);
    return size==n-4 && (nvm || data[14]==3); // mode 3 skips intermediate completions
}
struct HamiltonTags { unsigned uart,sleep,board; };
inline bool hamiltonTags(const uint8_t *nvm,unsigned n,HamiltonTags &tags){
    if(!hamiltonTlv(nvm,n,true))return false;
    HamiltonTags parsed{};
    for(unsigned off=4;off<n;){
        if(n-off<12)return false;
        const unsigned id=nvm[off]+(unsigned(nvm[off+1])<<8);
        const unsigned len=nvm[off+2]+(unsigned(nvm[off+3])<<8);
        if(len>n-off-12)return false;
        if(id==17){if(parsed.uart || len!=6)return false;parsed.uart=off+12;}
        if(id==27){if(parsed.sleep || len!=12)return false;parsed.sleep=off+12;}
        if(id==2){if(parsed.board || len!=6)return false;parsed.board=off+12;}
        off+=12+len;
    }
    if(!parsed.uart || !parsed.sleep || !parsed.board)return false;
    tags=parsed;
    return true;
}
// Exact HES DT selection, matching HnAdjustTags in the .117 HAL. Verify
// the whole overlay against the input before changing any byte. The
// temporary upload buffer is separate from the user's persistent seed.
struct HamiltonRfByte {uint16_t pos;uint8_t before,after;};
template<unsigned N>
inline unsigned hamiltonRf(uint8_t *nvm,unsigned n,const HamiltonRfByte (&edits)[N]){
    HamiltonTags tags{};
    if(N!=252 || n!=10140 || !hamiltonTags(nvm,n,tags) ||
       tags.board!=92 || tags.uart!=147 || tags.sleep!=291)return 0;
    constexpr struct Range {unsigned id,pos,len;} ranges[]={
        {36,519,60},{83,1930,15},{87,2237,160},{217,6456,80},{220,6704,228}};
    for(auto &r:ranges){
        const uint8_t *p=nvm+r.pos-12;
        if((p[0]+(unsigned(p[1])<<8))!=r.id || (p[2]+(unsigned(p[3])<<8))!=r.len)return 0;
    }
    unsigned changed=0;
    for(const auto &e:edits){
        bool safe=false;
        for(auto &r:ranges)if(e.pos>=r.pos && e.pos<r.pos+r.len)safe=true;
        if(!safe || nvm[e.pos]!=e.before)return 0;
        changed+=e.before!=e.after;
    }
    if(changed!=243)return 0;
    for(const auto &e:edits)nvm[e.pos]=e.after;
    return changed;
}
// HES .117 PatchDLManager::UpdateNewNvmFormat, UART without in-band
// sleep. Both fields live at header + 0x0d. The old offset in tag 27
// controls a different feature and must retain the factory value.
inline bool hamiltonUart(uint8_t *nvm,unsigned n,uint8_t baud,uint8_t *address){
    HamiltonTags tags{};
    if((baud!=0 && baud!=0x11) || !hamiltonTags(nvm,n,tags))return false;
    if(address && !controllerAddress(nvm+tags.board,address))return false;
    nvm[tags.uart+1]=baud;
    nvm[tags.sleep+1]&=uint8_t(~1u);
    return true;
}
}
