// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HesRgbWire.h"

namespace hes { namespace rgb {
// The .117 adapter constructs 1000..1005 locally on SUID discovery.
// Prefer an actual list when one is received. An invalid list never
// unlocks the static profile, even if a previous connection had six lamps.
struct Controller {
    QshSuid id{};
    Candidates candidates{};
    unsigned current=0;
    bool requireList=false;
    unsigned available=0,confirmed=0,lit=0,remaining=0,bad=0,accepted=0;
    unsigned serviceAcks=0,transportError=0,serviceError=0,asynchronousError=0;
    bool registry=false,subscribed=false,sawEmpty=false;
    unsigned touched=0;
    unsigned registryRequests=0;
    unsigned attempts=0,cleanups=0,failedOff=0,revoke=0;
    bool inventorySent=false,disabled=false;
    uint16_t sequence=0;
    uint64_t due=0,spacing=0,expiry[HesRgbZones]{};
    HesRgbRequest command{};
    Action pending{};
    void link(){
        auto old=sequence;
        auto errors=bad,acks=accepted,services=serviceAcks,unknown=lit|revoke;
        *this=Controller{};
        sequence=old;bad=errors;accepted=acks;serviceAcks=services;revoke=unknown;
    }
    // Remember an interrupted write across a short display blank or ADSP
    // restart. Only turn those zones off after rediscovering the controller.
    void blank(){
        revoke|=lit&~failedOff;
        if(command.mode!=HesRgbOff)remaining=0;
    }
    bool retry(uint64_t now){
        if(pending.txn || now<due || now-due<30000)return false;
        if(disabled){
            // An inconsistent inventory revokes write permission. A new
            // read-only discovery must obtain a real list before any write,
            // even when the new announcement contains exactly one SUID.
            link();requireList=true;
            return true;
        }
        if(motion::valid(id) || attempts<4)return false;
        attempts=0;return true;
    }
    // A SUID is an endpoint, not an authorization to send color data.
    // Probe only the list command for each distinct candidate. Never
    // apply the .117 single-device fallback to an ambiguous response.
    void nextCandidate(uint64_t now){
        ++bad;
        pending={};inventorySent=false;
        if(current+1<candidates.count){id=candidates.values[++current];return;}
        id={};candidates={};current=0;
        attempts=4;due=now;
    }
    HesRgbInfo status(bool online,bool dark,int power=0)const{
        return {unsigned(online),unsigned(motion::valid(id)),available,confirmed,
            remaining|(available&revoke),accepted,bad,unsigned(dark),power,failedOff,
            serviceAcks,transportError,serviceError,asynchronousError,
            unsigned(registry),registryRequests,attempts,0,0,0,0,0,0,0,0,0,0,{}};
    }
    void finish(bool ok,uint64_t now){
        const auto op=pending.op;
        if(op==Op::None)return;
        const unsigned affected=op==Op::State?(1u<<pending.zone):pending.effect.mask;
        const auto mode=pending.effect.mode;
        pending={};
        if(discovery(op)){
            if(!ok)++bad;
            due=now+600;
            return;
        }
        if(op==Op::List){
            if(!confirmed && requireList){nextCandidate(now);return;}
            // Older .117 firmware advertises only the SUID. Its own
            // adapter uses this same fixed profile without a list query.
            if(!confirmed && !disabled){available=HesRgbAll;confirmed=2;revoke&=available;}
            return;
        }
        if(!ok)++bad;
        else ++accepted;
        if(mode==HesRgbOff){
            for(unsigned k=0;k<HesRgbZones;k++)if(affected&(1u<<k))expiry[k]=0;
            if(ok){lit&=~affected;failedOff&=~affected;cleanups=0;}
            else if(++cleanups<3){spacing=now+100;return;}
            else {failedOff|=affected;cleanups=0;}
            revoke&=~affected;
        }else{
            // The peripheral may have started even when the ACK was lost.
            // Do not repeat the animation. Try to revoke just this request.
            lit|=affected;
            for(unsigned k=0;k<HesRgbZones;k++)if(affected&(1u<<k))
                expiry[k]=mode==HesRgbSolid?0:now+uint64_t(duration)*command.loops;
            if(!ok){
                // A six-zone command may have succeeded on earlier zones.
                // Revoke those as well, never unrelated previous effects.
                remaining=(touched|affected)&available;
                command={HesRgbOff,remaining,0,0};
                return;
            }
        }
        remaining&=~affected;
    }
    void reply(const Reply &r,uint64_t now,uint32_t local){
        if(r.lookup && !r.txn && !r.error && !r.registry && !motion::valid(r.found) &&
           motion::same(r.src,motion::lookup) && local==endpoint(Op::Lookup) &&
           subscribed && !disabled && !motion::valid(id)){
            sawEmpty=true;
            return; // keep the subscription and its original timeout
        }
        if(r.txn && local!=endpoint(pending.op))return;
        if(!r.txn && local!=endpoint(motion::valid(r.found)?
                (r.registry?Op::Registry:Op::Lookup):Op::State))return;
        if(r.txn){
            if(!pending.txn || pending.txn!=r.txn)return;
            if(!r.error && (discovery(pending.op) || pending.op==Op::List))return;
            if(pending.op==Op::State || pending.op==Op::Effects){
                if(!r.error && r.result.hasService)++serviceAcks;
                if(r.result.transport)transportError=r.result.transport;
                if(r.result.service)serviceError=r.result.service;
            }
            finish(!r.error,now);
        }else if(r.eventError && motion::valid(id) && motion::same(id,r.src)){
            if(pending.op==Op::List && requireList && !confirmed){nextCandidate(now);return;}
            // A source-scoped error may arrive after a generic QMI success.
            // It never completes a new transaction. Cancel queued enables
            // and use the existing bounded cleanup for possibly lit zones.
            if(!lit && !revoke && !remaining)return;
            asynchronousError=r.eventError;
            ++bad;
            blank();
        }else if(motion::valid(r.found) && motion::same(r.src,motion::lookup)){
            if(r.registry){
                if(!registryRequests || registry || disabled)return;
                registry=true;
                if(pending.op==Op::Registry){pending={};due=0;}
                return;
            }
            if(motion::valid(id) || !subscribed || disabled)return;
            candidates=r.candidates;
            current=0;
            requireList=requireList || candidates.count>1;
            id=r.found;
            pending={};due=0;
        }else if(r.list && motion::valid(id) && motion::same(id,r.src) && inventorySent){
            if(requireList && !confirmed && (r.error || !(r.mask&HesRgbAll))){nextCandidate(now);return;}
            if(pending.op==Op::List)pending={};
            const unsigned list=r.error?0:r.mask&HesRgbAll;
            if(!list || (confirmed==1 && available!=list)){
                disabled=true;due=now;++bad;
            }
            confirmed=1;
            available=disabled?0:list;
            // A real list can arrive after the fixed .117 fallback. If a
            // packet addressed a missing lamp, retire its transaction now.
            // A late ACK must never reintroduce an unavailable lamp into
            // lit/revoke or permanently block new requests after blanking.
            if(pending.txn){
                const unsigned sent=pending.op==Op::State?(1u<<pending.zone):pending.effect.mask;
                if(sent&~available){
                    ++bad;
                    if(pending.effect.mode)revoke|=sent&available;
                    pending={};
                    cleanups=0;
                }
            }
            remaining&=available;revoke&=available;
            lit&=available;failedOff&=available;
            for(unsigned k=0;k<HesRgbZones;k++)if(!(available&(1u<<k)))expiry[k]=0;
            if(!available)pending={};
        }
    }
    // Encoding a multi-zone animation happens outside the motion lock.
    // Revalidate after encoding in case the user stopped it in between.
    bool maySend(const Action &a,bool dark) const {
        if(!a.txn || pending.txn!=a.txn || disabled)return false;
        if(a.op!=Op::State && a.op!=Op::Effects)return true;
        const unsigned mask=a.op==Op::State?(1u<<a.zone):a.effect.mask;
        if(mask&~available)return false;
        return !a.effect.mode || (!dark && !(mask&revoke) && (mask&remaining)==mask);
    }
    bool request(const HesRgbRequest &r,bool dark){
        if(!hes_rgb_valid(&r) || disabled || !motion::valid(id) || (r.mask&~available) ||
           (dark && r.mode!=HesRgbOff))return false;
        if(r.mode==HesRgbOff && r.mask==available && (pending.txn || remaining || revoke)){
            blank();revoke|=r.mask;failedOff=0;return true;
        }
        if(pending.txn || remaining || revoke)return false;
        transportError=serviceError=asynchronousError=0;
        remaining=r.mask;command=r;cleanups=0;touched=0;failedOff&=~r.mask;
        return true;
    }
    bool waiting()const{
        return !disabled && (pending.txn || remaining || (revoke&available) ||
                              (!motion::valid(id) && attempts<4) ||
                              (motion::valid(id) && !inventorySent));
    }
    bool expire(uint64_t now,bool dark){
        if(pending.txn || disabled)return false;
        if(dark)blank();
        unsigned stop=revoke;
        if(!remaining){
            for(unsigned k=0;k<HesRgbZones;k++)
                if(expiry[k] && expiry[k]<=now)stop|=1u<<k;
        }
        stop&=available&~failedOff;
        if(!stop || remaining)return false;
        command={HesRgbOff,stop,0,0};
        remaining=stop;
        for(unsigned k=0;k<HesRgbZones;k++)if(stop&(1u<<k))expiry[k]=0;
        return true;
    }
    Action step(uint64_t now,bool dark){
        if(disabled)return {};
        if(dark)blank();
        if(pending.txn){
            if(now<due)return {};
            finish(false,now);
        }
        if(now<spacing)return {};
        Op op;
        unsigned zone=0;
        if(!motion::valid(id)){
            if(now<due || attempts>=4)return {};
            // Stock init makes up to three 5 s registry lookups. It
            // still queries the lamp when an older PD omits registry.
            if(!registry && registryRequests<3){++registryRequests;op=Op::Registry;}
            else {subscribed=true;++attempts;op=Op::Lookup;}
        }else if(!inventorySent){
            inventorySent=true;op=Op::List;
        }else{
            expire(now,dark);
            if(!remaining)return {};
            if(command.mode>HesRgbSolid){op=Op::Effects;command.mask=remaining;}
            else {op=Op::State;zone=__builtin_ctz(remaining);}
        }
        if(!++sequence)++sequence;
        due=now+(discovery(op)?5000:700);
        spacing=now+(op==Op::Registry?0:minPeriod);
        pending={op,id,command,zone,sequence,op==Op::Lookup && (sawEmpty || attempts>1)};
        if(op==Op::Effects)touched|=command.mask;
        else if(op==Op::State && command.mode==HesRgbSolid)touched|=1u<<zone;
        if(op==Op::Effects || (op==Op::State && command.mode==HesRgbSolid))lit|=touched&available;
        return pending;
    }
};
}}
