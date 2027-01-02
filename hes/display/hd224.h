// HES-W00 DSI0 only. No external DMA buffer, PLL, routing or power changes.
// Register offsets from HD224 stock msm_drm.ko kickoff_fifo_command,
// reset_cmd_fifo, cmd_engine_en, poll_dma_status and reset_trigger_controls.
#pragma once
namespace hd224 {
// HD224 TE stamps use the 19.2 MHz display reference. Stock DFPS profiles:
// 60/90/120/165/185/240 Hz, all 2% tolerance around 19200000/hz ticks.
// Full DCS profile set. Desktop scanout accepts only measured panel rates.
constexpr unsigned ticksFor(unsigned hz){
    return hz==240?80000u:hz==185?103784u:hz==165?116364u:
           hz==120?160000u:hz==90?213333u:hz==60?320000u:0u;
}
constexpr bool matchesRate(unsigned dt,unsigned hz){
    const unsigned ticks=ticksFor(hz);
    return ticks && dt>=ticks-ticks/50 && dt<=ticks+ticks/50;
}
// Non-blocking TE watcher equivalent to measure() for the display work loop.
struct RateWatch {
    unsigned last=~0u,matched=0,hz=0,gaps=0;
    void reset(unsigned){last=~0u;matched=hz=gaps=0;}
    bool observe(unsigned stamp,unsigned want){
        if(stamp==~0u){reset(want);return false;}
        if(last==~0u){last=stamp;return false;}
        // A workloop poll can see the same hardware edge several times.
        if(stamp==last)return false;
        const unsigned dt=stamp-last;
        last=stamp;
        if(matchesRate(dt,want)){
            gaps=0;
            if(++matched>=5){hz=want;return true;}
        }else{
            // A workloop delay can hide several edges. Tolerate a
            // bounded gap but never count an inferred TE. In particular,
            // repeated 60 Hz observations cannot confirm 120/240 Hz.
            const unsigned unit=ticksFor(want);
            const unsigned steps=unit && dt<=unit*5?(dt+unit/2)/unit:0;
            if(matched && gaps<2 && steps>=2 && steps<=4 && matchesRate(dt/steps,want)){
                ++gaps;return false;
            }
            matched=hz=gaps=0;
        }
        return false;
    }
};
// .117 dsi_ctrl_hw_cmn_kickoff_fifo_command: mov w0,#6; movk w0,#3,lsl #16.
constexpr unsigned fifoControl=0x30006;
// A brightness packet can finish while the next automatic MDP scan
// already owns the command engine. Only the issuer can retire its FIFO.
// Keep the original length and DMA acknowledgement across timer calls.
struct Pending {
    enum Result { Waiting, Complete, Failed };
    unsigned bytes=0,saved=0,dbv=0,since=0;
    bool ack=false,pageReady=false,notIssued=false;
    template<class Bus> Result finish(Bus &bus,unsigned now){
        if(!bytes || !bus.owned() || (bus.read(8)&31u))return Waiting;
        if((bus.read(4)&0x1f7)!=0x1f5 || bus.read(0x3c)!=0x14000000 ||
           (bus.read(0x84)&15)!=4 || (bus.read(0x390)&2) ||
           bus.read(0x15c)!=fifoControl || bus.read(0x4c)!=bytes ||
           bus.read(0x1ec))return Waiting;
        const unsigned irq=bus.read(0x110);
        if(irq==~0u || (irq&2))return Waiting;
        if(!ack && (irq&1)){
            if(bus.read(8)&31u)return Waiting;
            bus.write(0x110,(irq&0xaaaaaaaau)|1u);
            ack=true;
        }
        // A late transfer can be idle before its completion becomes
        // visible. Never claim success without reading the DONE bit.
        if(!ack && unsigned(now-since)<480)return Waiting;
        if(!bus.owned() || (bus.read(8)&31u) || (bus.read(0x110)&3u) ||
           bus.read(0x15c)!=fifoControl || bus.read(0x4c)!=bytes)return Waiting;
        bus.write(0x15c,0);
        bus.write(0x1ec,1);
        bus.delayUs(1);
        bus.write(0x1ec,0);
        bus.write(0x4c,saved);
        const bool ok=ack && !bus.read(0x15c) && !(bus.read(0x110)&1) &&
                      bus.read(0x4c)==saved;
        pageReady=ok && bytes==4;
        bytes=0;ack=false;
        return ok?Complete:Failed;
    }
};
template<class Bus> unsigned measure(Bus &bus) {
    unsigned t=bus.stamp(),last=0,count=0;
    for(unsigned i=0;i<150;i++){
        bus.sleepMs();
        unsigned now=bus.stamp();
        if(now==~0u)return 0;
        if(now==t)continue;
        const unsigned delta=now-t;
        t=now;
        // INTF TE timestamps use the 19.2 MHz display reference.
        const unsigned rate=
#ifdef HES_HD224_165
                            matchesRate(delta,240) ? 240 :
                            matchesRate(delta,185) ? 185 :
                            matchesRate(delta,165) ? 165 :
#endif
                            matchesRate(delta,120) ? 120 :
                            matchesRate(delta,90) ? 90 :
                            matchesRate(delta,60) ? 60 : 0;
        count=(rate && rate==last)?count+1:1;
        last=rate;
        if(rate && count>=5)return rate;
    }
    return 0;
}
template<class Bus, unsigned N>
bool send(Bus &bus,const unsigned (&words)[N],bool *issued=nullptr,
          Pending *pending=nullptr,unsigned now=0,bool atLatch=false){
    static_assert(N==1 || N==2 || N==13 || N==15);
    const unsigned ctrl=bus.read(4),dma=bus.read(0x3c),trigger=bus.read(0x84);
    const unsigned size=bus.read(0x4c),ext=bus.read(0x390);
    if(N>2)bus.record("HOST",ctrl,dma,trigger);
    // Require command mode only, 4 lanes, LP unicast, software trigger,
    // an idle pattern generator and no active command / pending completion.
    if((pending && pending->bytes) || (ctrl&0x1f7)!=0x1f5 || dma!=0x14000000 || (trigger&15)!=4 ||
       bus.read(0x15c) || bus.read(0x1ec) || (ext&2) || size==~0u ||
       (bus.read(8)&31) || (bus.read(0x110)&3) || !bus.owned()){
        // Losing the short idle window before the trigger does not
        // poison subsequent slider updates. Re-select the page on retry.
        if(pending && !pending->bytes){
            pending->pageReady=false;
            pending->notIssued=true;
        }
        return false;
    }
    if(pending)pending->notIssued=false;
    bus.write(0x15c,fifoControl);
    for(unsigned w:words)bus.write(0x17c,w);
    if(N&1)bus.write(0x17c,0); // align the FIFO, not the DMA length
    bus.write(0x4c,N*4);
    bus.write(0x90,1);
    if(issued)*issued=true;
    if(pending){
        pending->bytes=N*4;pending->saved=size;pending->since=now;
        pending->pageReady=false;
        // Keep startup timing unchanged. Runtime DCS shares the display
        // work loop with presentation and must not poll across a frame.
        // A confirmed flip can offer a brief idle window. In that path,
        // sample once and leave a late DONE to the ordinary timer.
        if(!atLatch)for(unsigned n=0;n<16 && !(bus.read(0x110)&1);n++)bus.delayUs(10);
        return pending->finish(bus,now)==Pending::Complete;
    }
    bool done=false;
    for(unsigned n=0;n<1000;n++){
        unsigned irq=bus.read(0x110);
        if(irq==~0u)break;
        if((irq&1) && !(bus.read(8)&11)){
            bus.write(0x110,(irq&0xaaaaaaaaU)|1u);
            done=true;
            break;
        }
        bus.delayUs(10);
    }
    if(bus.read(8)&11)return false; // never reset an active transfer
    bus.write(0x15c,0);
    bus.write(0x1ec,1);
    bus.delayUs(1);
    bus.write(0x1ec,0);
    bus.write(0x4c,size);
    return done && bus.read(0x15c)==0 && !(bus.read(0x110)&1);
}
// Wuji wuji_hw_probes.c / wuji_dsi_build_dcs_bl_cmd, adapted to the
// HD224's 14-bit range and mandatory page select. On HES .117,
// dsi_panel_update_backlight swaps DBV when bl-inverted-dbv is present.
// honor_lcdkit_set_backlight then stores a little-endian halfword at +1.
template<class Bus> bool brightness(Bus &bus,unsigned dbv,bool *issued=nullptr,
                                    Pending *pending=nullptr,unsigned now=0,bool atLatch=false){
    // Only the second packet can change the backlight. If the host
    // rejects it before the trigger, the previous level is still valid.
    if(issued)*issued=false;
    if(pending)pending->notIssued=false;
    if(dbv>0x3fffu || (dbv && dbv<8))return false;
    const unsigned page[]={0x801500feu};
    const unsigned level[]={0xc0390003u,0xff000051u|((dbv>>8)<<8)|((dbv&255u)<<16)};
    if(pending && pending->bytes)return false;
    if(!(pending && pending->pageReady) && !send(bus,page,nullptr,pending,now,atLatch)){
        // On blank, spend at most 64 us of this latch window getting
        // page zero acknowledged. Never reset a busy FIFO.
        if(!atLatch || dbv || !pending || !pending->bytes)return false;
        for(unsigned i=0;i<32 && pending->bytes && bus.owned();i++){
            bus.delayUs(2);
            if(!(bus.read(8)&31u))pending->finish(bus,now);
        }
        if(!pending->pageReady)return false;
    }
    if(pending)pending->dbv=dbv;
    return send(bus,level,issued,pending,now,atLatch);
}
#if defined(HES_HIDPI) || defined(HES_TABLET_UI)
// HD224 timing-switch DT packets each request LAST. Check the host before
// every short LP transaction. Reuse only the verified HES payload bytes.
template<class Bus, unsigned N>
unsigned sequence(Bus &bus,const unsigned (&words)[N]){
    static_assert(N==13 || N==15);
    if(!words[0])return 0;
    unsigned sent=0;
    // A prior frame may still own the command path. Wait only before
    // starting a sequence, never interrupt or reset an active transfer.
    unsigned initial=bus.read(8), status=initial;
    if(status&31){
        unsigned waits=0;
        while(status!=~0u && (status&31) && waits<20){
            bus.sleepMs();
            status=bus.read(8);
            ++waits;
        }
        bus.record("IDLEWAIT",initial,status,waits);
        if(status&31){bus.record("DCSSEQ",N,0,status);return 0;}
    }
    for(unsigned word:words){
        const unsigned packet[]={word|0x80000000u};
        if(!send(bus,packet))break;
        ++sent;
    }
    bus.record("DCSSEQ",N,sent,bus.read(8));
    return sent;
}
#endif
#ifdef HES_HD224_165
// Use only the verified LP short packets for this panel. Require two
// independent TE samples even for a mode already active on entry.
template<class Bus,unsigned N>
bool switchMode(Bus &bus,unsigned from,unsigned target,const unsigned (&cmd)[N]){
    const auto sent=sequence(bus,cmd);
    if(sent!=N)return false;
    for(unsigned i=0;i<80;i++)bus.sleepMs();
    const unsigned a=measure(bus);
    for(unsigned i=0;i<40;i++)bus.sleepMs();
    const unsigned b=measure(bus);
    bus.record("RATECHECK",from,a,b);
    return a==target && b==target && bus.owned();
}
template<class Bus>
unsigned backTo120(Bus &bus){
    if(!bus.owned())return 60;
    if(switchMode(bus,165,120,hd120))return 120;
    if(bus.owned()){
        const bool restored=sequence(bus,hd60)==13;
        bus.record("RATEBACK",restored,restored?measure(bus):0,165);
    }
    return 60;
}
template<class Bus>
unsigned selectHigh(Bus &bus){
    const unsigned before=measure(bus);
    bus.record("HERTZ",before,0,0);
    if((before!=60 && before!=120 && before!=165) || !bus.open() || !bus.owned())return 60;
    if(before==165){
        const unsigned confirmed=measure(bus);
        bus.record("RATECHECK",before,before,confirmed);
        if(confirmed==165 && bus.owned())return 165;
    }else{
        bus.record("FIFOCFG",fifoControl,bus.read(8),bus.read(0x110));
        bus.record("HOST",bus.read(4),bus.read(0x3c),bus.read(0x84));
        if(switchMode(bus,before,165,hd165))return 165;
    }
    // A failed or partial attempt is not proof of the previous mode.
    // sequence() rechecks ownership and idle status before each packet.
    return backTo120(bus);
}
#endif
#if defined(HES_HIDPI) || defined(HES_TABLET_UI)
// Stock DFPS command for each timing profile: verbatim LP-mode DCS packets.
template<class Bus> unsigned command(Bus &bus,unsigned hz){
    switch(hz){
    case 60:  return sequence(bus,hd60);
    case 90:  return sequence(bus,hd90);
    case 120: return sequence(bus,hd120);
    case 165: return sequence(bus,hd165);
    case 185: return sequence(bus,hd185);
    case 240: return sequence(bus,hd240);
    default:  return 0;
    }
}
constexpr unsigned expectedPackets(unsigned hz){
    if(hz!=60 && hz!=90 && hz!=120 && hz!=165 && hz!=185 && hz!=240)return 0;
    return hz==90 || hz==120 ? 15u : 13u;
}
// Stock dfps_custom verification: two independent TE measurements after the
// command sequence. Blocking form is for startup and host replay only.
template<class Bus>
bool switchRate(Bus &bus,unsigned from,unsigned target){
    if(!bus.owned() || command(bus,target)!=expectedPackets(target))return false;
    for(unsigned i=0;i<80;i++)bus.sleepMs();
    const unsigned a=measure(bus);
    for(unsigned i=0;i<40;i++)bus.sleepMs();
    const unsigned b=measure(bus);
    bus.record("RATECHECK",from,a,b);
    return a==target && b==target && bus.owned();
}
// Select one of the six stock rates; never resets a busy or unowned host.
// Falls back to the stock 60 Hz profile when a switch cannot be confirmed.
template<class Bus>
unsigned selectRate(Bus &bus,unsigned target){
    if(expectedPackets(target)!=13 && expectedPackets(target)!=15)return 0;
    const unsigned before=measure(bus);
    bus.record("HERTZ",before,0,0);
    if(!bus.owned())return 0;
    if(before==target){
        const unsigned confirmed=measure(bus);
        bus.record("RATECHECK",before,before,confirmed);
        return confirmed==target && bus.owned()?target:0;
    }
    if(switchRate(bus,before?before:60,target))return target;
    if(bus.owned()){
        const unsigned restored=command(bus,60)==13 && measure(bus)==60;
        bus.record("RATEBACK",restored,measure(bus),target);
    }
    return 0;
}
#endif
template<class Bus> unsigned select(Bus &bus){
    const unsigned before=measure(bus);
    bus.record("HERTZ",before,0,0);
    if(before==120){
#if defined(HES_HIDPI) || defined(HES_TABLET_UI)
        const unsigned confirmed=measure(bus);
        bus.record("RATECHECK",before,before,confirmed);
        if(confirmed!=120)return 60;
#endif
        return 120;
    }
    if(before!=60 || !bus.open())return 60;
#if defined(HES_HIDPI) || defined(HES_TABLET_UI)
    bus.record("FIFOCFG",fifoControl,bus.read(8),bus.read(0x110));
    bus.record("HOST",bus.read(4),bus.read(0x3c),bus.read(0x84));
    const unsigned completed=sequence(bus,hd120);
    if(!completed)return 60;
    if(completed==15){
        for(unsigned i=0;i<80;i++)bus.sleepMs();
        const unsigned first=measure(bus);
        for(unsigned i=0;i<40;i++)bus.sleepMs();
        const unsigned second=measure(bus);
        bus.record("RATECHECK",before,first,second);
        if(first==120 && second==120)return 120;
    }
    // Never reset or send further packets to a busy or unowned host.
    const bool restored=sequence(bus,hd60)==13;
    bus.record("RATEBACK",restored,restored?measure(bus):0,completed);
#else
    bool sent=send(bus,hd120);
    unsigned after=sent?measure(bus):0;
    bus.record("HERTZ",before,sent,after);
    if(sent && after==120)return 120;
    if(sent && !after){
        bool restored=send(bus,hd60);
        bus.record("RATEBACK",restored,restored?measure(bus):0,0);
    }
#endif
    return 60;
}
}
