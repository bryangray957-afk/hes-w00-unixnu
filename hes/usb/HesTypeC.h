// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include "../../sheng/drivers/QcomDwc3/QcomUcsi.h"

// HES .117 ucsi_qti_glink::ucsi_callback and ucsi_qti_glink_write. The
// PMIC_RTR_SOCCP_APPS channel is already owned by HesBattery. Use Sheng's
// wire codec. Only a stalled initial 2.1 handshake may reset the PPM
// interface once. Never reset the physical connector or request a role swap.
namespace hesusb {
enum class Role : unsigned { Unknown, Detached, PowerOnly, Device, Host, Display };
inline Role roleOf(unsigned state){return Role(state&7);}
inline unsigned generationOf(unsigned state){return state>>3;}
// A dock may first report VBUS alone, then its data role or DP pin
// assignment. Don't commit EP0 to HS in that intermediate generation.
// Unknown is allowed for the boot gadget before the first UCSI reply.
inline bool parkGadget(Role r){
    return r==Role::PowerOnly || r==Role::Detached || r==Role::Host || r==Role::Display;
}
// One EP0 queue can precede the first UCSI status, but it must never
// survive into the next device generation. Keep the binding across
// in-place address retries, including the 100 ms host approval delay.
struct DeviceCable {
    unsigned bound=0;
    bool changed(unsigned live,bool connected=false){
        switch(roleOf(live)){
            case Role::Host:case Role::Display:return true;
            case Role::PowerOnly:return !connected; // don't cut an active transfer on a transient report
            case Role::Detached:return !connected || bound;
            case Role::Device:
                if(!bound)bound=live;
                return bound!=live;
            default:return false;
        }
    }
};
struct TypeC {
    enum Phase : unsigned { Idle, Discover, Get, Read, AckCC, ReadCC, AckCI, ReadCI };
    enum Command : unsigned { Status, PpmReset, Enable, Capability, Notify };
    enum Fault : unsigned { None, Deadline, Geometry, WriteReply, ReadReply, Version,
                            Connector, Ack, InvalidStatus, Setup, Superseded, NotQueued };
    static constexpr uint64_t notifications=kUcsiCmdEnableMin |
            (1ull<<30) | (1ull<<28) | (1ull<<27) | (1ull<<18);
    Phase phase;
    Command command;
    unsigned misses, lastCci, lastSize, lastRc, lastFailure, lastPhase, lastCommand, lastFault;
    bool setupTried, configured, seenStatus, sentStatus, displayActive, stale, resumeSetup;
    unsigned queueRc, setupRetries;
    unsigned setupProgress() const {
        return unsigned(setupTried)|(unsigned(configured)<<1)|(unsigned(seenStatus)<<2);
    }
    QcomUcsi wire;
    alignas(8) uint8_t packet[QCOM_UCSI_MAX_MESSAGE];
    unsigned bytes,sequence,raw,staged,attempts,errors,compactReads;
    uint64_t due,deadline,expires;
    // A powered cable can announce a downstream function before PD
    // negotiation removes it. Confirm that function on a later status.
    // Reuse the existing host-status timer, never wait in a GLINK callback.
    uint64_t cableUntil;
    static constexpr unsigned hostPollMs=360,cableSettleMs=3*hostPollMs;
    Role role;
    bool waiting,changed,again,haveStatus,connectChange;
    unsigned state() const {return (sequence<<3)|unsigned(role);}
    bool busy() const {return phase!=Idle;}
    uint64_t supply() const {
        // GET_CONNECTOR_STATUS bits 16..20 include the negotiated power
        // mode, attachment and power direction. Ignore transient CCI bits.
        // A PD dock may swap only power while remaining an xHCI host.
        return (uint64_t(state())<<5)|((raw>>16)&31u);
    }
    void publish(Role next,bool newCable=false){
        if(next!=role || newCable)++sequence;
        role=next;
    }
    void reset(){
        publish(Role::Unknown);
        wire={}; phase=Idle; due=deadline=expires=cableUntil=0;
        bytes=raw=staged=attempts=0;
        misses=lastCci=lastSize=lastRc=lastFailure=lastPhase=lastCommand=lastFault=0;
        command=Status;
        setupTried=configured=seenStatus=sentStatus=displayActive=stale=false;
        resumeSetup=false;queueRc=setupRetries=0;
        waiting=changed=again=haveStatus=connectChange=false;
    }
    void expire(uint64_t now){
        if(expires && now>=expires){
            expires=cableUntil=0;raw=0;
            publish(Role::Unknown);
        }
    }
    void recover(uint64_t now,Fault fault){
        ++errors;
        if(fault==Deadline && bytes){
            lastSize=bytes;lastRc=queueRc;fault=NotQueued;
        }
        lastPhase=phase;lastCommand=command;lastFault=fault;lastFailure=lastCci;
        // Count a validated status transaction even if the transport never
        // acquired a TX intent. Bad discovery frames alone cannot license
        // a reset. Never send a second reset after an ambiguous completion.
        if(command==Status && (sentStatus || phase==Get) && !seenStatus &&
           misses<2 && fault!=Superseded && fault!=Geometry)++misses;
        if(command==Enable || command==Capability || command==Notify){
            // Rediscover and drain a late completion before restarting the
            // notification sequence. A rejected capability is not retriable.
            resumeSetup=fault!=Setup && setupRetries<2;
            if(resumeSetup)++setupRetries;
        }
        queueRc=0;
        sentStatus=stale=false;
        command=Status;
        // After a lost write response rediscover CCI. Do not replay a write
        // into a busy PPM and do not accept an old status after a new attach.
        bytes=0; waiting=again=changed=haveStatus=false;
        phase=Idle;
        if(attempts<5)++attempts;
        due=now+(role==Role::Host?80u:(100u<<attempts));
        expire(now);
    }
    void complete(uint64_t now){
        phase=Idle;
        if(haveStatus && !again){
            seenStatus=true;
            resumeSetup=false;
            raw=staged;
            ucsi_apply_conn_status(&wire,raw);
            Role next=Role::Detached;
            if(wire.connected){
                next=Role::PowerOnly;
                if(wire.usb){
                    if(wire.partner==kUcsiPartnerDfp)next=Role::Device;
                    if(wire.partner==kUcsiPartnerUfp || wire.partner==kUcsiPartnerCableUfp)
                        next=Role::Host;
                }
            }
            // USB data role and power direction are independent on a PD dock.
            // Firmware owns source/sink and VBUS. Do not request a swap.
            const bool edge=(raw&(1u<<14))!=0;
            const bool fresh=edge && !connectChange;
            // HES-W00 F5YoQz: 803d5804 (cable + UFP) -> 801b0804
            // (same cable, no USB) -> pin C + HPD. Starting xHCI at
            // the first report forces a reset in the middle of DP entry.
            // Do not delay an ordinary UFP, a live dock, or DP itself.
            if(next==Role::Host && wire.partner==kUcsiPartnerCableUfp &&
               (role!=Role::Host || fresh)){
                if(!cableUntil || fresh)cableUntil=now+cableSettleMs;
                if(now<cableUntil)next=Role::PowerOnly;
                else cableUntil=0;
            }else cableUntil=0;
            publish(next,fresh);
            connectChange=edge;
            attempts=0;
            expires=now+3500;
            due=now+(next==Role::Host || cableUntil?hostPollMs:1000);
        }else due=now;
        changed=again=haveStatus=sentStatus=false;
    }
    bool write() const {return phase==Get || phase==AckCC || phase==AckCI;}
    // A PAN notification can arrive independently between discovering
    // the stalled PPM and obtaining a GLINK intent for the reset.
    void tick(uint64_t now,bool video=false){
        displayActive=video;
        expire(now);
        if(displayActive && command==PpmReset && phase==Get && !waiting){
            recover(now,Superseded);return;
        }
        if(busy() && now>=deadline){recover(now,Deadline);return;}
        if(waiting || bytes || now<due)return;
        if(phase==Idle){
            deadline=now+1200;
            phase=Discover;
        }
        if(!write()){bytes=ucsi_read_request(packet);return;}
        if(wire.buffer_bytes!=48 && wire.buffer_bytes!=QCOM_UCSI_V2_BUFFER){recover(now,Geometry);return;}
        const uint64_t request=command==PpmReset?kUcsiReset:command==Enable?kUcsiCmdEnableMin:
              command==Capability?kUcsiGetCapability:command==Notify?notifications:kUcsiStatus;
        const uint64_t cmd=phase==Get?request:phase==AckCC?kUcsiAckCommand:kUcsiAckChange;
        bytes=ucsi_write_request(&wire,packet,cmd);
    }
    void sent(){
        if(phase==Get && command==Status)sentStatus=true;
        if(phase==Get && (command==PpmReset || command==Enable))setupTried=true;
        queueRc=0;
        bytes=0;waiting=true;
    }
    void begin(Command op,uint64_t now){
        command=op;phase=Get;due=now;
        deadline=now+(op==PpmReset?3000u:1200u);
        haveStatus=false;sentStatus=false;
    }
    bool receive(const uint8_t *p,unsigned n,uint64_t now){
        if(!p || n<12 || ucsi_get32(p)!=QCOM_UCSI_OWNER)return false;
        const unsigned op=ucsi_get32(p+8);
        if(op==kUcsiOpNotify){
            // .117 sends a 24-byte notification, including CCI. A completion
            // also generates a notification. Only act on connector 1 changes.
            if(n==24 && ((ucsi_get32(p+12)>>1)&127)==1){
                if(phase==Idle)due=0;
                else if(phase==ReadCI || (!changed && (phase==ReadCC || phase==AckCC)))again=true;
            }
            return true;
        }
        if(!waiting || ucsi_get32(p+4)!=1 || op!=(write()?kUcsiOpWrite:kUcsiOpRead))return true;
        lastSize=n;
        lastRc=write()?(n==16?ucsi_get32(p+12):0):ucsi_get32(p+n-4);
        if(now>=deadline){recover(now,Deadline);return true;}
        waiting=false;due=now;
        if(write()){
            if(n!=16 || lastRc){recover(now,WriteReply);return true;}
            phase=phase==Get?Read:phase==AckCC?ReadCC:ReadCI;
            return true;
        }
        if((n!=64 && n!=QCOM_UCSI_MAX_MESSAGE) || lastRc){
            recover(now,ReadReply);return true;
        }
        const unsigned v=ucsi_get16(p+12);
        // .117 ucsi_callback accepts a reply shorter than its v2 maximum.
        // Only use the two known wire envelopes. Bound MessageIn by bytes
        // actually present, independently of the negotiated write length.
        if(v<0x100 || v>0x210 ||
           (phase!=Discover && (v!=wire.version || n>wire.buffer_bytes+16))){
            recover(now,Version);return true;
        }
        if(v>0x120 && n==64)++compactReads;
        const unsigned cci=ucsi_get32(p+12+kUcsiOffCci);
        lastCci=cci;
        if(cci&kUcsiCciBusy){due=now+20;return true;}
        const unsigned ci=(cci>>1)&127;
        if(ci>1){recover(now,Connector);return true;}
        if(phase==Discover){
            wire.version=v;
            wire.buffer_bytes=v<=0x120?48:QCOM_UCSI_V2_BUFFER;
            changed=ci==1;
            // Clear an orphaned completion, without treating it as our data.
            stale=(cci&kUcsiCciCommandComplete)!=0;
            if(stale)phase=AckCC;
            else if(v==0x210 && !configured && !seenStatus && !displayActive &&
                    role==Role::Unknown && (resumeSetup || (cci&kUcsiCciResetComplete) ||
                                            (!setupTried && misses>=2))){
                // Leave a functioning PPM alone. A remote already reporting
                // reset complete can go directly to the basic notification
                // handshake. Do not issue any additional resets this session.
                const bool enable=resumeSetup || (cci&kUcsiCciResetComplete);
                resumeSetup=false;
                if(enable)setupTried=true;
                changed=false;
                begin(enable?Enable:PpmReset,now);
            }else begin(Status,now);
        }else if(phase==Read && command==PpmReset){
            if(cci&(kUcsiCciError|kUcsiCciNotSupported)){recover(now,Setup);return true;}
            if(cci&kUcsiCciResetComplete)begin(Enable,now);
            else due=now+20;
        }else if(phase==Read && (cci&kUcsiCciCommandComplete)){
            const unsigned size=(cci>>8)&255;
            changed=changed || ci==1;
            haveStatus=!(cci&(kUcsiCciError|kUcsiCciNotSupported)) && size<=n-16-kUcsiOffMessageIn;
            if(command==Status){
                haveStatus=haveStatus && size>=4;
                if(haveStatus)staged=ucsi_get32(p+12+kUcsiOffMessageIn);
            }else if(command==Capability){
                haveStatus=haveStatus && size>=5 && (p[12+kUcsiOffMessageIn+4]&127)==1;
            }
            if(!haveStatus)lastFailure=cci;
            phase=AckCC;
        }else if((phase==ReadCC || phase==ReadCI) && (cci&kUcsiCciAckComplete)){
            if(cci&kUcsiCciError){recover(now,Ack);return true;}
            if(stale){
                stale=false;changed=again=false;phase=Idle;due=now+20;
                return true;
            }
            if(!haveStatus){
                lastCci=lastFailure;
                recover(now,command==Status?InvalidStatus:Setup);return true;
            }
            if(command!=Status){
                if(command==Notify)configured=true;
                // Connector changes are consumed only after a fresh status.
                begin(command==Enable?Capability:command==Capability?Notify:Status,now);
                return true;
            }
            if(phase==ReadCC && changed)phase=AckCI;
            else{
                if(ci==1)again=true;
                complete(now);
            }
        }else due=now+20;
        return true;
    }
};
}
