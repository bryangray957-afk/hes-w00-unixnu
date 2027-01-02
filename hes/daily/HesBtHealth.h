// SPDX-License-Identifier: BSD-2-Clause-Patent
// The H4 owner feeds only complete commands and genuine controller events.
// Keep scalar counters only. Never retain names, payloads, keys or addresses.
#pragma once
#include <stdint.h>
#include "HesBtScan.h"
namespace hes {
struct BtHealth {
    struct Pending { unsigned op; uint64_t until; };
    Pending wait[5];
    BtScanAddress address;
    unsigned commands,replies,resets,lastOp,failed,status,late,lastLate;
    unsigned classic,legacy,extended,accepted,denied,scanOp,scanStatus,brReports,leReports;
    unsigned connectable,discoverable,inquiryDone,inquiryCancelled;
    // BR/EDR query, mode and enabled report formats only. Never store
    // the filter payload (it may contain an address), names or EIR data.
    unsigned access,units,mode,formats,filter,nameRequests,nameReplies,shortEir;
    unsigned pendingMode,pendingFormats,pendingFilter;
    // Aggregate HID evidence only. These count reports, including repeats,
    // not distinct devices. Advertising data remains in the H4 parser.
    unsigned brInputs,leInputs,appearances,responses,named,badAd;
    // One hint from the local panel may affect ONE already-requested,
    // unrestricted, active scan. It neither starts nor prolongs discovery.
    // Only these two fields are shared with the local IOKit client.
    uint64_t focusUntil;
    unsigned focusRequests;
    unsigned focused,focusAccepted,brLinks,leLinks,directed;
    bool awaitingFocus;
    void foreground(bool start,uint64_t now){
        if(start)__atomic_fetch_add(&focusRequests,1u,__ATOMIC_RELAXED);
        __atomic_store_n(&focusUntil,start?now+14000:0,__ATOMIC_RELEASE);
    }
    unsigned requests() const {return __atomic_load_n(&focusRequests,__ATOMIC_RELAXED);}
    bool focus(uint8_t *p,unsigned n,uint64_t now){
        // Exact H4 form of the 26C5035r foreground preset seen on HES.
        // Keep the 30 ms RX window, address, PHY and policy. Do not touch
        // background, accept-list, extended, initiation or connection timing.
        if(!p || n!=11 || p[0]!=1 || p[1]!=11 || p[2]!=32 || p[3]!=7 ||
           p[4]!=1 || word(p+5)!=480 || word(p+7)!=48 || p[9]>3 || p[10])return false;
        uint64_t until=__atomic_load_n(&focusUntil,__ATOMIC_ACQUIRE);
        if(!until || now>=until || until-now>14000 ||
           !__atomic_compare_exchange_n(&focusUntil,&until,uint64_t(0),false,
                                        __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return false;
        p[5]=96;p[6]=0; // 60 ms between windows, instead of 300 ms
        ++focused;
        awaitingFocus=true;
        return true;
    }
    struct ScanWindow {unsigned kind,interval,window,policy;};
    ScanWindow scan,pendingScan;
    static ScanWindow parameters(unsigned op,const uint8_t *p,unsigned n){
        unsigned pos=0,policy=0,extra=0;
        if(op==0x200b && n==10 && p[8]<=3){
            pos=3;policy=p[9];
        }else if(op==0x2041 && n>=11 && p[3]<=3){
            // Each enabled PHY has its own five bytes. Report LE 1M when
            // present, otherwise LE Coded. Never combine the two timings.
            if(!((n==11 && (p[5]==1 || p[5]==4)) || (n==16 && p[5]==5)))return {};
            pos=6;policy=p[4];extra=p[5]==4?2:0;
        }else return {};
        const unsigned interval=word(p+pos+1),window=word(p+pos+3);
        if(policy>3 || p[pos]>1 || window<4 || window>interval)return {};
        return {1u+p[pos]+extra,interval,window,policy};
    }
    struct Ad {
        bool flags,input,appearance,name;
        bool decode(const uint8_t *p,unsigned size){
            for(unsigned at=0;at<size;){
                const unsigned len=p[at++];
                if(!len){
                    while(at<size)if(p[at++])return false;
                    return true;
                }
                if(len>size-at)return false;
                const unsigned type=p[at];
                if(len==2 && type==1 && (p[at+1]&3u))flags=true;
                if(type==2 || type==3){
                    if((len-1)&1)return false;
                    for(unsigned off=1;off<len;off+=2)
                        if(word(p+at+off)==0x1812)input=true;
                }
                if(len>=3 && type==0x16 && word(p+at+1)==0x1812)input=true;
                if(len==3 && type==0x19 && (word(p+at+1)>>6)==15)appearance=true;
                if(len>1 && (type==8 || type==9))name=true;
                at+=len;
            }
            return true;
        }
    };
    // Last BTCLASSIC field retained for older log readers. CEytWe sends
    // the exact event mask selected by the OS, including partial masks.
    static constexpr unsigned adjustedMasks=0;
    void controllerDown(){
        close();
        address.controllerDown();
    }
    static unsigned word(const uint8_t *p){return p[0]|(unsigned(p[1])<<8);}
    static int index(unsigned op){
        switch(op){
        case 0x0c03:return 0; // Reset
        case 0x0401:return 1; // Inquiry
        case 0x200b:case 0x2041:return 2; // LE parameters
        case 0x200c:case 0x2042:return 3; // LE enable
        case 0x1001:return 4; // Read local version
        default:return -1;
        }
    }
    // A late completion can arrive after the 2 s watch expired. Only count
    // success for a request observed in this tty session. Never reset here.
    void expire(uint64_t now){
        for(auto &p:wait)if(p.op && p.until && now>=p.until){
            ++late;lastLate=p.op;p.until=0;
        }
    }
    void close(){
        foreground(false,0);
        awaitingFocus=false;
        for(auto &p:wait)p={};
        address.close();
        pendingMode=pendingFormats=pendingFilter=0;
        pendingScan=scan={};
        access=units=mode=formats=filter=0;
    }
    void tx(const uint8_t *p,unsigned n,uint64_t now){
        if(!p || n<3 || n!=3u+p[2])return;
        const unsigned op=word(p);
        ++commands;lastOp=op;
        address.tx(op,p,n);
        // Core Vol 4 E, Set Event Mask bits 1, 33 and 46. Report only
        // successful settings. Zero denotes unknown, not disabled.
        if(op==0x0c01)
            pendingFormats=n==11?8u | ((p[3]>>1)&1u) | (p[7]&2u) | ((p[8]>>4)&4u):0;
        if(op==0x0c45)pendingMode=(n==4 && p[3]<=2)?p[3]+1:0;
        if(op==0x0c05){
            pendingFilter=0;
            if(n==4 && !p[3])pendingFilter=1;
            if(n>=5 && p[3]==1 && p[4]<=2)pendingFilter=2+p[4];
        }
        if(op==0x0419 && n==13)++nameRequests;
        if(op==0x0401 && n==8){
            access=(p[4]!=0x8b || p[5]!=0x9e)?3u:p[3]==0x33?1u:p[3]==0?2u:3u;
            units=p[6];
        }
        const int slot=index(op);
        if(slot<0)return;
        if(op==0x0c03)close();
        if(slot==2)pendingScan=parameters(op,p,n);
        if(slot==3){
            if((op==0x200c && n!=5) || (op==0x2042 && n!=9) || p[3]!=1){
                wait[3]={};return;
            }
            if(op==0x200c)++legacy;else ++extended;
        }
        if(slot==1)++classic;
        wait[slot]={op,now+2000};
    }
    void rx(const uint8_t *e,unsigned n){
        if(!e || n<2 || n!=unsigned(e[1])+2)return;
        // Successful ACL link events, not necessarily HID or paired devices.
        if(e[0]==3 && n==13 && !e[2] && e[11]==1){++brLinks;return;}
        if(e[0]==0x3e && n>=4 && !e[3] &&
           ((e[2]==1 && n==21) || (e[2]==10 && n==33) ||
            (e[2]==0x29 && n==36))){++leLinks;return;}
        if(e[0]==7 && n==257 && !e[2]){++nameReplies;return;}
        if(e[0]==1 && n==3 && !e[2]){++inquiryDone;return;}
        if(n>=3 && (e[0]==2 || e[0]==0x22 || e[0]==0x2f)){
            const unsigned count=e[2];
            if(count && ((e[0]!=0x2f && n==3+14*count) ||
                         (e[0]==0x2f && count==1 && n==257))){
                brReports+=count;
                // Standard Inquiry Result includes two reserved octets.
                // RSSI and Extended Inquiry Result include one.
                for(unsigned i=0;i<count;i++){
                    const unsigned cod=3+14*i+(e[0]==2?9:8);
                    if((e[cod+1]&31)==5)++brInputs;
                }
            }
            else if(e[0]==0x2f)++shortEir;
            return;
        }
        if(e[0]==0x3e && n>=4 && (e[2]==2 || e[2]==13)){
            const unsigned count=e[3],base=e[2]==2?10:24;
            unsigned at=4,canConnect=0,visible=0,hid=0,looks=0,rsp=0,names=0,invalid=0,aimed=0;
            for(unsigned i=0;i<count;i++){
                if(n-at<base)return;
                const unsigned data=at+base-(base==10?1:0);
                const unsigned length=e[data-1],size=base+length;
                if(size>n-at)return;
                // A scan response isn't another connectable advertisement.
                // Only classify complete advertising data. Count flags, never
                // retain addresses, device names or any advertising payload.
                const unsigned type=e[at];
                const bool adv=base==10?type<=1:(type&0x69u)==1;
                if(adv)++canConnect;
                if(adv && (base==10?type==1:(type&4)!=0))++aimed;
                if(base==10?type<=4:!(type&0x60)){
                    Ad ad{};
                    if(ad.decode(e+data,length)){
                        if(adv && ad.flags)++visible;
                        if(ad.input || ad.appearance)++hid;
                        if(ad.appearance)++looks;
                        if(ad.name)++names;
                        if(base==10?type==4:(type&8)!=0)++rsp;
                    }else{
                        ++invalid;
                    }
                }
                at+=size;
            }
            if(at==n){
                leReports+=count;connectable+=canConnect;discoverable+=visible;directed+=aimed;
                leInputs+=hid;appearances+=looks;responses+=rsp;named+=names;badAd+=invalid;
            }
            return;
        }
        // A credit-only Command Complete has opcode zero and no return
        // parameters. Do not count it as the reply to a transmitted command.
        if(n==5 && e[0]==0x0e && word(e+3)==0){
            address.credit=e[2];return;
        }
        if(n<6 || (e[0]!=0x0e && e[0]!=0x0f))return;
        const unsigned op=word(e+(e[0]==0x0e?3:4));
        // Command Status and status-only replies have fixed lengths. In
        // particular, don't release a held batch for a malformed 0x2005.
        if(n!=6 && (e[0]==0x0f || op==0x2005 || op==0x200b ||
                    op==0x200c || op==0x2041 || op==0x2042 || op==0x0c03))return;
        const unsigned rc=e[e[0]==0x0e?5:2];
        if(e[0]==0x0e || rc){
            const auto commit=[&](unsigned &active,unsigned &next){
                if(next && !rc && n==6)active=next;
                next=0;
            };
            if(op==0x0c01)commit(formats,pendingFormats);
            if(op==0x0c45)commit(mode,pendingMode);
            if(op==0x0c05)commit(filter,pendingFilter);
        }
        if(op==0x0402 && e[0]==0x0e && n==6 && !rc)++inquiryCancelled;
        ++replies;
        address.rx(op,rc,e[e[0]==0x0e?2:3],e[0]==0x0e);
        if(rc){failed=op;status=rc;}
        const int slot=index(op);
        if(slot<0 || wait[slot].op!=op)return;
        if(slot==2){
            if(e[0]!=0x0e && !rc)return;
            if(awaitingFocus && !rc && op==0x200b && pendingScan.kind==2 &&
               pendingScan.interval==96 && pendingScan.window==48 && !pendingScan.policy)
                ++focusAccepted;
            awaitingFocus=false;
            if(!rc)scan=pendingScan;
            pendingScan={};
        }
        wait[slot]={};
        if(!slot && !rc)++resets;
        if(slot>=1 && slot<=3){
            if(rc){++denied;scanOp=op;scanStatus=rc;}
            else if(slot!=2){
                ++accepted;
                if(slot==3)++address.started;
            }
        }
    }
};
}
