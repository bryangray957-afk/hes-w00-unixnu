// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
namespace hes {
// Core Vol 4 E 7.8.10-11. Hamilton rejects scan enable (0x12) with
// own-address type 1/3 until LE Set Random Address has completed. As in
// sheng's address_first, serialize the address command ahead of scanning.
// This transport never reads the daemon's address store or pairing keys.
// All state is owned by the one UART worker. Count only actual wire replies.
struct BtScanAddress {
    unsigned waitingParams,requested,configured,own,duplicate;
    unsigned guestOK,localSent,localOK,localStatus,started,aborted;
    unsigned firstError,firstStatus;
    unsigned credit,epoch,guestPending;
    uint64_t deadline;
    bool ready,guestSet,localTried,pending,deferred,discard,resetting,awaitSetup;
    void close(){
        ready=false;waitingParams=configured=0;
        if(deferred)discard=true;
    }
    // Use only after isolating the physical controller. A tty close alone
    // must still drain any private completion belonging to the old epoch.
    void controllerDown(){
        if(deferred)++aborted;
        ready=guestSet=localTried=pending=deferred=discard=resetting=awaitSetup=false;
        waitingParams=requested=configured=own=duplicate=credit=epoch=guestPending=0;
        deadline=0;
    }
    void tx(unsigned op,const uint8_t *p,unsigned n){
        // Without H4 framing. A new controller reset invalidates *all*
        // parameter and address state, including an older session's grant.
        if(op==0x0c03 && n==3){
            close();resetting=true;guestSet=localTried=false;guestPending=0;
            firstError=firstStatus=0;
        }
        if(op==0x2005 && n==9 && !pending)++guestPending;
        if(op==0x200b || op==0x2041){
            waitingParams=configured=0;
            if((op==0x200b && n==10) || (op==0x2041 && n>=11)){
                requested=op==0x200b?p[8]:p[3];
                if(requested<=3)waitingParams=op;
            }
        }
        if(op==0x200c || op==0x2042){
            if(n>=5 && p[3]==1)duplicate=p[4];
        }
        // HCI Host Number Of Completed Packets is exempt from credits.
        if(op!=0x0c35 && credit)--credit;
    }
    void rx(unsigned op,unsigned rc,unsigned slots,bool complete){
        credit=slots;
        if(rc && !firstError){firstError=op;firstStatus=rc;}
        if(op==0x0c03 && resetting && (complete || rc)){
            resetting=false;ready=complete && !rc;
        }
        if(op==waitingParams && op && (complete || rc)){
            if(complete && !rc){
                configured=op;own=requested;
            }
            waitingParams=0;
        }
        if(op==0x2005 && (complete || rc)){
            if(pending){
                pending=false;localStatus=rc;
                if(complete && !rc)++localOK;
            }else if(guestPending){
                --guestPending;
                // Failure to replace an earlier accepted address leaves
                // that address intact. A rejected first write grants none.
                if(complete && !rc){guestSet=true;++guestOK;}
            }
        }
    }
    // Only an H4 command boundary may start a split. This is also used
    // when the parameters arrived in the same tty write as the enable.
    static bool enables(const uint8_t *cmd,unsigned n,unsigned params){
        if(n<6 || cmd[0]!=1 || cmd[2]!=0x20 || cmd[4]!=1 || n!=4u+cmd[3])return false;
        if(params==0x200b)return n==6 && cmd[1]==12 && cmd[5]<=1;
        if(params==0x2041)return n==10 && cmd[1]==66 && cmd[5]<=2;
        return false;
    }
    // Never touch public scans, advertising-set addresses or guest keys.
    bool needs(const uint8_t *cmd,unsigned n)const{
        return ready && credit && !guestSet && !guestPending && !localTried &&
               !deferred && (own==1 || own==3) && enables(cmd,n,configured);
    }
    template<class Random> static bool temporary(uint8_t *out,const uint8_t *bd,Random random){
        // Non-resolvable private address, generated once for this missing
        // scan address. HCI octets are little-endian. Never reuse BD_ADDR.
        for(unsigned tries=0;tries<4;tries++){
            random(out,6);
            out[5]&=0x3f;
            unsigned any=0,notOnes=0,diff=0,rev=0;
            for(unsigned i=0;i<6;i++){
                any|=out[i];notOnes|=out[i]^(i==5?0x3fu:0xffu);
                diff|=out[i]^bd[i];rev|=out[i]^bd[5-i];
            }
            if(any && notOnes && diff && rev)return true;
        }
        return false;
    }
    void begin(unsigned generation,uint64_t now){
        localTried=deferred=pending=true;discard=awaitSetup=false;
        epoch=generation;deadline=now+1500;localStatus=256;++localSent;
    }
    // Only the driver's own Set Random Address response is private.
    // The guest sees all of its real completions, including a failed scan.
    bool ownsReply(const uint8_t *e)const{
        if(!pending || e[0]!=4 || e[2]!=4)return false;
        unsigned off=e[1]==14?4:e[1]==15?5:0;
        return off && e[off]==5 && e[off+1]==0x20;
    }
};
}
