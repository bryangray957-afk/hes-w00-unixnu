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
    unsigned adjustedMasks;
    // Separate inquiry-complete from the three formats of Inquiry
    // Result. Hamilton may deliver a basic, RSSI or extended result
    // according to both peers. Leave disabled inquiries, every unrelated
    // event, LE masks and connection filters under bluetoothd's control.
    void inquiryMask(uint8_t *h4,unsigned n){
        if(n!=12 || h4[0]!=1 || word(h4+1)!=0x0c01 || h4[3]!=8 || !(h4[4]&1))return;
        if((h4[4]&2) && (h4[8]&2) && (h4[9]&0x40))return;
        h4[4]|=2;h4[8]|=2;h4[9]|=0x40;
        ++adjustedMasks;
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
        for(auto &p:wait)p={};
        address.close();
        pendingMode=pendingFormats=pendingFilter=0;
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
        if(e[0]==7 && n==257 && !e[2]){++nameReplies;return;}
        if(e[0]==1 && n==3 && !e[2]){++inquiryDone;return;}
        if(n>=3 && (e[0]==2 || e[0]==0x22 || e[0]==0x2f)){
            const unsigned count=e[2];
            if(count && ((e[0]!=0x2f && n==3+14*count) ||
                         (e[0]==0x2f && count==1 && n==257)))brReports+=count;
            else if(e[0]==0x2f)++shortEir;
            return;
        }
        if(e[0]==0x3e && n>=4 && (e[2]==2 || e[2]==13)){
            const unsigned count=e[3],base=e[2]==2?10:24;
            unsigned at=4,canConnect=0,visible=0;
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
                if(adv){
                    ++canConnect;
                    for(unsigned pos=data;pos<data+length;){
                        const unsigned len=e[pos++];
                        if(!len || len>data+length-pos)break;
                        if(len==2 && e[pos]==1 && (e[pos+1]&3u)){++visible;break;}
                        pos+=len;
                    }
                }
                at+=size;
            }
            if(at==n){leReports+=count;connectable+=canConnect;discoverable+=visible;}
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
