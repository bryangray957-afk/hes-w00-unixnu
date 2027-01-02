// SPDX-License-Identifier: BSD-2-Clause-Patent
// Same worker callbacks and wrapped guest FIFO as the image. No live radio.
#include <cstdio>
#include <cstdint>
#include <algorithm>
#include <cassert>
#include <cstring>
#include <vector>
#include "HesBtHealth.h"
#include "HesBtBridge.h"
#include "HesBtInput.h"
#define BT_TTY_FIFO HES_BT_RING
#define MIN(a,b) std::min<unsigned>((a),(b))
#include "bt-fifo.inc"
#undef MIN
using Bytes=std::vector<uint8_t>;
static uint64_t uptime;
static unsigned session,randomCalls;
static uint64_t nowMs(){return uptime;}
static int hes_bt_epoch_active(unsigned epoch){return session==epoch;}
static void read_random(void *v,unsigned n){
    assert(n==6);++randomCalls;
    // Refuse the two reserved values and the public address, then retry.
    memset(v,randomCalls==1?0:randomCalls==2?255:randomCalls==3?7:0xaa,n);
}
struct BtLeAssist;
static void btLeOnTxAcl(BtLeAssist&,const uint8_t *,unsigned){}
static void btLeResetLinks(BtLeAssist&){}
static void btLeOnRxEvent(BtLeAssist&,const uint8_t *,unsigned){}
static void btLeRewriteTxCmd(BtLeAssist&,uint8_t *,unsigned){}
#include "bt-discovery.inc"
struct BtLeAssist {
    bool fastInterval;
    BtH4Parser txH4,rxH4;
    hes::BtBatch txFramer;
};
struct BtCtx {
    struct {uintptr_t va;} se;
    uint8_t bdaddr[6];
    BtLeAssist le;
};
static Bytes wire;
static bool uartTxBytes(uintptr_t,const uint8_t *p,unsigned n,BtCtx*){
    wire.insert(wire.end(),p,p+n);return true;
}
#include "HesBtLive.inc"
static BtCtx b;
static hes_bt_input h4;
static uint8_t ring[HES_BT_RING];
static unsigned pos,filled,chunk;
static uint64_t lost;
static void tx(const Bytes &p){
    for(unsigned i=0;i<p.size();i+=chunk){
        unsigned sent=1000;
        assert(btTxSendFramed(&b,p.data()+i,std::min<unsigned>(chunk,p.size()-i),session,sent));
    }
}
static Bytes rx(const Bytes &p){
    for(unsigned i=0;i<p.size();i+=chunk){
        const unsigned n=std::min<unsigned>(chunk,p.size()-i);
        assert(hes_bt_receive(&h4,ring,pos,&filled,p.data()+i,n,true,&lost)==n);
        btH4Feed(b.le.rxH4,b.le,true,p.data()+i,n);
        assert(!lost);
    }
    Bytes out(filled);
    if(filled)bt_tty_fifo_get(ring,&pos,&filled,out.data(),filled);
    return out;
}
static void begin(uint8_t own,bool ex=false,bool supplied=false){
    observedBt={};b={};h4={};wire.clear();pos=HES_BT_RING-2;filled=0;session=21;
    uptime=100;randomCalls=0;
    h4.local_reply=hes_bt_private_ack;
    memset(b.bdaddr,7,6);
    b.le.fastInterval=(chunk&1)!=0;
    tx({1,3,12,0});
    Bytes reset={4,14,4,1,3,12,0};assert(rx(reset)==reset);
    if(supplied){
        tx({1,5,32,6,1,2,3,4,5,20});
        Bytes ack={4,14,4,1,5,32,0};
        assert(rx(ack)==ack && observedBt.address.guestOK==1);
    }
    if(ex)tx({1,65,32,8,own,0,1,1,40,0,30,0});
    else tx({1,11,32,7,1,40,0,30,0,own,0});
    Bytes params={4,14,4,1,uint8_t(ex?65:11),32,0};
    assert(rx(params)==params && observedBt.address.own==own);
    wire.clear();
}
static void foreground(){
    const Bytes active={1,11,32,7,1,224,1,48,0,1,0};
    Bytes fast=active;fast[5]=96;fast[6]=0;
    const Bytes ok={4,14,4,1,11,32,0};
    for(chunk=1;chunk<=24;++chunk){
        begin(1,false,true);
        assert(!observedBt.requests());
        tx(active);assert(wire==active && rx(ok)==ok);
        hes_bt_foreground(true);
        // A scan request cannot retime an ACL payload or another preset.
        Bytes acl={2,1,0,11,0};
        acl.insert(acl.end(),active.begin(),active.end());
        wire.clear();tx(acl);assert(wire==acl);
        for(unsigned i:{4u,5u,6u,7u,8u,10u}){
            Bytes other=active;other[i]^=1;
            wire.clear();tx(other);assert(wire==other && rx(ok)==ok);
        }
        wire.clear();tx(active);assert(wire==fast);
        assert(observedBt.requests()==1 && observedBt.focused==1 && !observedBt.focusAccepted);
        assert(rx(ok)==ok && observedBt.focusAccepted==1);
        assert(observedBt.scan.kind==2 && observedBt.scan.interval==96 && observedBt.scan.window==48);
        wire.clear();tx(active);assert(wire==active && rx(ok)==ok && observedBt.scan.interval==480);
        for(unsigned why=0;why<4;++why){
            hes_bt_foreground(true);
            if(why==0)hes_bt_foreground(false);
            if(why==1)uptime+=14000;
            if(why==2)observedBt.close();
            if(why==3)observedBt.controllerDown();
            wire.clear();tx(active);assert(wire==active && rx(ok)==ok);
        }
        hes_bt_foreground(true);
        Bytes bad=ok;bad.back()=18;
        wire.clear();tx(active);assert(wire==fast && rx(bad)==bad);
        assert(observedBt.focused==2 && observedBt.focusAccepted==1 && observedBt.scan.interval==480);
        Bytes br(14),le(22),enhanced(34),v2(37);
        br[0]=4;br[1]=3;br[2]=11;br[12]=1;
        for(Bytes *p:{&le,&enhanced,&v2}){
            (*p)[0]=4;(*p)[1]=62;(*p)[2]=uint8_t(p->size()-3);
            (*p)[3]=p==&le?1:p==&enhanced?10:41;
            (*p)[4]=1;assert(rx(*p)==*p);
            (*p)[4]=0;assert(rx(*p)==*p);
        }
        assert(rx(br)==br && observedBt.brLinks==1 && observedBt.leLinks==3);
        Bytes directed={4,62,12,2,1,1,0,42,42,42,42,42,42,0,199};
        assert(rx(directed)==directed && observedBt.directed==1);
    }
    puts("Hamilton foreground timing, expiry, rejection, session shutdown and real ACL event shapes OK");
}
int main(){
    foreground();
    const Bytes legacy={1,12,32,2,1,1},ext={1,66,32,6,1,0,0,0,0,0};
    for(chunk=1;chunk<=24;chunk++)for(bool ex:{false,true}){
        const Bytes &cmd=ex?ext:legacy;
        auto &a=observedBt.address;
        for(unsigned type=0;type<4;type++){
            begin(type,ex,true);tx(cmd);
            assert(!randomCalls && wire==cmd && !a.deferred);
            begin(type,ex);
            tx(cmd);
            if(!(type&1)){assert(!randomCalls && wire==cmd && !a.deferred);continue;}
            assert(randomCalls==4 && wire.size()==10 && wire[1]==5 && wire[9]==42 && a.pending);
            unsigned sent=0;
            assert(btTxResume(&b,sent) && !sent);
            // An ACL payload looking like our command completion stays visible.
            Bytes acl={2,1,0,7,0,4,14,4,1,5,32,0};
            assert(rx(acl)==acl && a.pending);
            Bytes bad={4,14,5,1,5,32,0,0};
            assert(rx(bad)==bad && a.pending && !a.credit && !a.localOK);
            assert(btTxResume(&b,sent) && !sent);
            pos=HES_BT_RING-(chunk%7+1);
            // Completion split anywhere in the ring with an adjacent event.
            Bytes evt={4,14,4,0,5,32,0,4,16,1,3};
            assert(rx(evt)==Bytes({4,16,1,3}) && !a.pending && !a.credit && a.localOK==1);
            assert(btTxResume(&b,sent) && !sent);
            Bytes grant={4,14,3,1,0,0};
            assert(rx(grant)==grant);
            wire.clear();assert(btTxResume(&b,sent) && wire==cmd && sent==cmd.size());
            assert(btTxResume(&b,sent) && !sent);
            Bytes result={4,14,4,1,cmd[1],32,0};
            assert(rx(result)==result && observedBt.accepted==1 && a.started==1);
            Bytes reports={4,62,12,2,1,0,0,1,2,3,4,5,6,0,210};
            assert(rx(reports)==reports && observedBt.leReports==1);
            wire.clear();tx(cmd);assert(wire==cmd && !a.deferred);
        }
        begin(1,ex);Bytes disable=cmd;disable[4]=0;tx(disable);assert(wire==disable);
        begin(1,ex);tx(cmd);
        assert(rx({4,15,4,12,1,5,32}).empty() && !a.localOK && a.localStatus==12);
        unsigned sent=0;
        wire.clear();assert(btTxResume(&b,sent) && wire==cmd);
        Bytes refusal={4,14,4,1,cmd[1],32,18};
        assert(rx(refusal)==refusal && !a.started && observedBt.denied==1);
        begin(1,ex);tx(cmd);++session;
        assert(rx({4,14,4,1,5,32,0}).empty());
        assert(btTxResume(&b,sent) && !sent && a.aborted);
        begin(1,ex);tx(cmd);uptime+=1500;
        assert(!btTxResume(&b,sent) && !sent);
        observedBt.controllerDown();
        assert(a.aborted==1 && !a.pending && !a.deferred && !a.credit && !a.ready);
        begin(1,ex);tx(cmd);++session;
        assert(btTxResume(&b,sent) && a.discard && a.pending && !sent);
        assert(rx({4,14,4,0,5,32,0}).empty() && !a.pending && !a.credit);
        uptime+=1501;
        assert(btTxResume(&b,sent) && !sent && a.aborted==1 && !a.deferred);
        // A guest that has already provided a successful address keeps
        // it if a replacement fails. A rejected first write can recover.
        for(bool prior:{false,true}){
            begin(1,ex,prior);
            tx({1,5,32,6,1,2,3,4,5,16});
            assert(a.guestPending==1 && a.guestSet==prior && !a.needs(cmd.data(),cmd.size()));
            Bytes rejected={4,14,4,1,5,32,12};
            assert(rx(rejected)==rejected && !a.guestPending && a.guestSet==prior);
            wire.clear();tx(cmd);assert(a.pending==!prior);
        }
    }
    // A command after ACL/SCO/ISO or a credit-exempt packet is a real
    // boundary even if part of the data crossed two tty writes.
    chunk=1024;
    for(bool ex:{false,true})for(const Bytes &prefix:{
        Bytes{2,1,0,6,0,1,12,32,2,1,1}, // ACL containing a scan lookalike
        Bytes{3,2,0,1,0xaa},Bytes{5,1,0,2,0xc0,1,2},
        Bytes{1,0x35,12,5,1,7,0,1,0}}){
        const Bytes &cmd=ex?ext:legacy;
        for(unsigned cut=0;cut<=prefix.size();++cut){
            begin(1,ex);
            tx(Bytes(prefix.begin(),prefix.begin()+cut));
            Bytes suffix(prefix.begin()+cut,prefix.end());
            suffix.insert(suffix.end(),cmd.begin(),cmd.end());
            const Bytes following={2,2,0,2,0,8,9};
            suffix.insert(suffix.end(),following.begin(),following.end());
            unsigned sent=0;
            assert(btTxSendFramed(&b,suffix.data(),suffix.size(),session,sent));
            assert(sent==prefix.size()+10-(prefix[0]==1 && cut!=prefix.size()?0:cut));
            assert(observedBt.address.pending && wire.size()==prefix.size()+10);
            assert(std::equal(prefix.begin(),prefix.end(),wire.begin()) && wire[prefix.size()+1]==5);
            assert(rx({4,14,4,1,5,32,0}).empty());
            wire.clear();
            assert(btTxResume(&b,sent) && sent==cmd.size()+following.size());
            Bytes expected=cmd;
            expected.insert(expected.end(),following.begin(),following.end());
            assert(wire==expected && !observedBt.address.pending);
        }
    }
    // Do not insert before a guest-issued Set Random Address batched
    // with the scan command. The guest owns its completion.
    begin(1);
    Bytes guest={1,5,32,6,1,2,3,4,5,20};
    guest.insert(guest.end(),legacy.begin(),legacy.end());
    tx(guest);
    assert(wire.size()==10 && !randomCalls && observedBt.address.awaitSetup);
    const Bytes guestAck={4,14,4,1,5,32,0};
    assert(rx(guestAck)==guestAck);
    unsigned sent=0;
    assert(btTxResume(&b,sent) && wire==guest && !randomCalls && !observedBt.address.pending);
    for(bool ex:{false,true})for(unsigned rc:{0u,12u}){
        const Bytes &cmd=ex?ext:legacy;
        const Bytes params=ex?Bytes{1,65,32,8,1,0,1,1,40,0,30,0}:Bytes{1,11,32,7,1,40,0,30,0,1,0};
        Bytes both=params;
        both.insert(both.end(),cmd.begin(),cmd.end());
        const Bytes ack={4,14,4,1,params[1],32,uint8_t(rc)};
        // Every split (including the exact command boundary) must yield
        // the same bytes, same credit decisions and same real guest ACK.
        for(chunk=1;chunk<=both.size();++chunk){
            begin(0,ex);tx(both);
            auto &a=observedBt.address;
            assert(wire==params && !a.pending && a.deferred && a.awaitSetup);
            assert(btTxResume(&b,sent) && !sent);
            assert(rx(ack)==ack && !a.waitingParams);
            wire.clear();assert(btTxResume(&b,sent));
            if(!rc){
                assert(a.pending && wire.size()==10 && sent==10 && wire[1]==5);
                assert(rx(guestAck).empty());
                wire.clear();assert(btTxResume(&b,sent));
            }else assert(!randomCalls);
            assert(wire==cmd && sent==cmd.size() && !a.pending && !a.deferred);
        }
        begin(0,ex);tx(both);++session;uptime+=2000;
        assert(btTxResume(&b,sent) && !sent && !observedBt.address.deferred && wire==params);
    }
    // Real H4 splits, an unrelated LE event mask, disabled inquiries
    // and the already-correct mask. Never add or swallow an HCI reply.
    for(chunk=1;chunk<=13;++chunk){
        begin(0);
        const Bytes mask={1,1,12,8,1,2,3,4,8,1,7,8};
        Bytes want=mask;want[4]=3;want[8]=10;want[9]=65;
        tx(mask);assert(wire==mask && observedBt.adjustedMasks==0);
        Bytes ack={4,14,4,1,1,12,0};
        assert(rx(ack)==ack && observedBt.formats==8);
        Bytes off=mask;off[4]=0;
        Bytes le=mask;le[2]=32;
        for(const auto &msg:{off,le,want}){
            wire.clear();tx(msg);assert(wire==msg && observedBt.adjustedMasks==0);
        }
    }
    puts("Hamilton scan address sequencing, mixed H4 batches, private completion isolation, credit, rejection, reset and reopen OK");
}
