// Called only on the primary NativeLegacyDisplay work loop. No panel access
// from the touch producer. No display interrupt or change to the vsync source.
// PMK8850 APID lookup follows IcelandButtonsProbe, with the live HES key map.
// Use only the EE0 observer for PON, never its command/IRQ configuration.
#ifdef HES_DP
extern "C" void hes_rgb_blank();
#endif
#ifdef HES_PANEL_WAKE
extern "C" void hes_gpu_panel_wake(bool);
#endif
struct DailyIO {
    MapWin core{},ids{},owners{},gpio{},obs{};
    HdBus bus{};
    hd224::Pending pending{};
    hes::DailyKeys keys{};
    hes::Light light{};
    hes::LightRamp ramp{};
    unsigned apid=0,release=0,failures=0,attempts=0;
    unsigned keyFailures=0;
    uint64_t reconnect=0;
    uint64_t due=0,keysDue=0,blockedAt=0,powerStart=0;
    unsigned fadeSteps=0,maxDelta=0,busy=0;
    bool started=false,online=false,sent=false,retry=false;
    bool fine=false,deferred=false,commandFailed=false,blankIssued=false,rebase=false;
    void touchGate(bool block,unsigned reason){
        const unsigned before=__atomic_exchange_n(&hes_panel_dark,unsigned(block),__ATOMIC_ACQ_REL);
        if(before!=unsigned(block))log3("TOUCHGATE",block,reason,light.applied);
#ifdef HES_DP
        if(!before && block)hes_rgb_blank();
#endif
#ifdef HES_PANEL_WAKE
        // Only a confirmed positive DBV following a dark gate can start
        // the one-shot floor. Cancellation and timeout releases cannot.
        if(before!=unsigned(block) && (block || reason==3))hes_gpu_panel_wake(!block);
#endif
    }
    bool valid(unsigned i) const {
        const auto id=rd(ids.va,4*i);
        return id!=~0u && (id&0x80001fffu)==0x80000013u && !(rd(owners.va,4*i)&7);
    }
    bool attach(){
        if(!mapMmio(core,0xc400000,4096) || (rd(core.va,0)>>28)!=8)return false;
        unsigned count=rd(core.va,4)&8191u;
        if(!count || count>2048 || !mapMmio(ids,0xc403000,8192) ||
           !mapMmio(owners,0xc42a000,8192))return false;
        unsigned found=0;
        for(unsigned i=0;i<count;i++)if(valid(i)){apid=i;++found;}
        if(found!=1 || !mapMmio(obs,0xc4c0000+32*apid,32) ||
           !mapMmio(gpio,0xf165000,4096))return false;
        uint8_t type=0,sub=0;
        return readPon((volatile uint32_t *)obs.va,4,type) && type==1 &&
               readPon((volatile uint32_t *)obs.va,5,sub) && sub==9;
    }
    static void close(MapWin &w){if(w.map)w.map->release();w={};}
    void detach(){
        close(obs);close(gpio);close(owners);close(ids);close(core);online=false;
    }
    void stop(){
#ifdef HES_PANEL_WAKE
        hes_gpu_panel_wake(false);
#endif
        if(sent)hes_send_buttons(0);
        if(started && bus.host.va && !pending.bytes && bus.owned() &&
           (blankIssued || light.dark || light.applied==0))
            hd224::brightness(bus,light.lit());
        detach();close(bus.host);*this={};
        __atomic_store_n(&hes_panel_status,0u,__ATOMIC_RELEASE);
        __atomic_store_n(&hes_panel_request,0u,__ATOMIC_RELEASE);
        __atomic_store_n(&hes_panel_dark,0u,__ATOMIC_RELEASE);
    }
    void schedule(uint64_t now,unsigned ms,bool ambient=false){
        rebase=pending.bytes==8;
        // A previous zero may reach the glass after this request. Do not
        // discard the wake because its target matches the old lit level.
        if(blankIssued && !light.dark)light.dirty=true;
        ramp.reset(light.applied,light.target(),now,ms,ambient);
        attempts=fadeSteps=maxDelta=busy=0;
        blockedAt=0;retry=fine=deferred=commandFailed=false;due=now;
    }
    void request(hes::Action a,uint64_t now){
        if(a==hes::None || a==hes::Auto)return;
        if(a==hes::Louder || a==hes::Quieter){
            if(!sent && hes_send_buttons(a==hes::Louder?4:8)){
                sent=true;
                release=3;
                log3("VOLUME",a==hes::Louder?1:0,1,0);
            }
            return;
        }
        if(!bus.host.va)return;
        // A repeated key event must not restart an in-flight restore.
        if(a==hes::Wake && !light.dark)return;
        bool dark=light.dark;
        light.act(a);
        if(dark!=light.dark){
            powerStart=now;
            // Cancellation before the zero-level packet hit the bus must
            // never leave Goodix suppressing awake taps.
            if(light.dark)touchGate(true,1);
            else if(!blankIssued && light.applied)touchGate(false,2);
        }
        schedule(now,300);
    }
    void completeLevel(unsigned dbv,uint64_t now){
        if((ramp.ambient || fine) && ramp.duration){
            unsigned diff=dbv>light.applied?dbv-light.applied:light.applied-dbv;
            if(diff>maxDelta)maxDelta=diff;
            ++fadeSteps;
        }
        light.applied=dbv;light.dirty=light.target()!=dbv;
        if(rebase){
            ramp.reset(dbv,light.target(),now,ramp.duration?ramp.duration:72,ramp.ambient);
            rebase=false;
        }
        if(dbv)blankIssued=false;
        // Release on the first confirmed visible level even when
        // a fade or another slider command is still pending.
        if(!light.dark && dbv && __atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE))
            touchGate(false,3);
        if(powerStart && !light.dirty && now>=powerStart){
            log3("KEYLAT",unsigned(!dbv),unsigned(now-powerStart),attempts);
            powerStart=0;
        }
        if(!light.dirty && fadeSteps)log3("FADE",fadeSteps,maxDelta,busy);
        if(!light.dirty || attempts>=8)log3("DBV",dbv,light.level,attempts);
        const bool verifiedLit=light.dark && dbv;
        attempts=failures=0;blockedAt=0;due=verifiedLit?now:now+12;commandFailed=false;
        if(verifiedLit)retry=true;
    }
    void apply(uint64_t now,bool atLatch=false){
        retry=false;
        if(!bus.host.va)return;
        bool timedOut=false;
        if(pending.bytes){
            const bool level=pending.bytes==8;
            const auto result=pending.finish(bus,unsigned(now));
            // A busy page packet must still reach the blank timeout below.
            // Retain FIFO ownership until it can safely be retired.
            if(result==hd224::Pending::Complete && level){
                completeLevel(pending.dbv,now);
                return;
            }
            if(result==hd224::Pending::Waiting && level && !pending.dbv &&
               blankIssued && light.dark){
                // The blank was actually issued. Do not manufacture a
                // wake while a late DONE still owns the FIFO. Let an
                // explicit power key supersede it at any time.
                retry=unsigned(now-pending.since)<480;
                return;
            }
            if(result==hd224::Pending::Failed){
                timedOut=commandFailed=true;
                rebase=false;
                if(blankIssued && !light.dark)light.dirty=true;
                if(!attempts){attempts=1;blockedAt=now;}
            }
        }
        if(!light.dirty || now<due){pending.pageReady=false;return;}
        // Only issue LP commands while the two pipes belong to our current
        // front surface. If busy, defer instead of blocking the display loop.
        if(!pending.bytes && !commandFailed && bus.owned() && !(bus.read(8)&31u)){
            // A stream of system updates can finish while the DPU still
            // owns the command window. Continue from the last real DBV.
            if(deferred){
                ramp.reset(light.applied,light.target(),now,120,ramp.ambient);
                deferred=false;
            }
            // First power press also verifies a nonzero command before blank.
            unsigned dbv=(light.dark && light.applied==~0u)?light.lit():
                           ramp.next(now,light.applied,light.target());
            if(fine && ramp.duration && dbv && light.applied && light.applied!=~0u){
                // The native slider can supply its own interpolated stream.
                // Bound catch-up after missed slots without a second long fade.
                unsigned cap=light.applied/16;
                if(cap<16)cap=16;
                if(dbv>light.applied+cap)dbv=light.applied+cap;
                else if(dbv+cap<light.applied)dbv=light.applied-cap;
            }
            if(dbv==light.applied && !(blankIssued && !light.dark)){
                light.dirty=light.target()!=dbv;
                attempts=0;blockedAt=0;pending.pageReady=false;
                due=now+12;return;
            }
            bool issued=false;
            const bool confirmed=hd224::brightness(bus,dbv,&issued,&pending,unsigned(now),atLatch);
            if(!dbv && issued)blankIssued=true;
            if(confirmed){completeLevel(dbv,now);return;}
            if(pending.bytes){retry=true;if(!attempts++)blockedAt=now;return;}
            if(pending.notIssued){++busy;retry=true;}
            else commandFailed=true;
        }else{
            if(!pending.bytes)pending.pageReady=false;
            ++busy;retry=true;
        }
        if(!attempts++)blockedAt=now;
        if(!timedOut && (now<blockedAt || now-blockedAt<480))return;
        retry=false;
        // No DCS command was attempted. Keep only the newest lit target
        // and back off while ownership is busy, without spinning or issuing
        // a command in a pending frame. Blank, wake and failure recovery
        // keep the original, bounded policy.
        if(!commandFailed && !light.dark && light.applied &&
           light.applied!=~0u && !__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)){
            if(!deferred)log3("DBVDEFER",light.target(),light.applied,attempts);
            deferred=true;due=now+(now-blockedAt<2000?36:120);
            return;
        }
        commandFailed=false;pending.pageReady=false;
        if(!failures++){
            log3("DBVWAIT",light.target(),bus.read(8),bus.read(0x110));
            log3("DBVCMD",bus.read(0x15c),bus.read(0x4c),pending.bytes);
            // R175f wake diagnostics, HES DSI0 only. These are the .117
            // get_error_status offsets. Never clear a shared W1C cause.
            log3("DBVERR",bus.read(0xc),bus.read(0x68),bus.read(0x120));
        }
        // Protect a possible late blank until a positive level completes.
        // An ownership timeout or page-only failure cannot darken the
        // panel. It must never turn a lit display into a wake-only screen.
        const bool restoring=blankIssued || light.applied==0;
        light.dark=false; light.dirty=restoring;
        if(!restoring){touchGate(false,4);powerStart=0;}
        ramp={};
        if(restoring)light.applied=~0u;
        attempts=0;due=now+500;
    }
    void publish(){
        unsigned status=light.level |
             (light.dark?HesDark:0u) | (light.dirty?HesBusy:0u) |
             (bus.host.va?HesDisplay:0u) | (online?HesKeys:0u) |
             (failures?HesFailed:0u);
        __atomic_store_n(&hes_panel_position,light.position,__ATOMIC_RELEASE);
        __atomic_store_n(&hes_panel_status,status,__ATOMIC_RELEASE);
    }
    bool hasRequest() const {
        return __atomic_load_n(&hes_panel_request,__ATOMIC_ACQUIRE);
    }
    void dropDarkRequest(){
        if(light.dark && hasRequest())
            (void)__atomic_exchange_n(&hes_panel_request,0u,__ATOMIC_ACQ_REL);
    }
    void afterLatch(uint64_t now){
        // Serialized with tick(). Only service work it already attempted.
        // A new slider, power or wake request goes through tick first.
        dropDarkRequest();
        if(!started || !retry || commandFailed || now<due || hasRequest() ||
           !bus.host.va || !bus.owned() || (bus.read(8)&31u))return;
        apply(now,true);
        publish();
    }
    void tick(uint64_t now){
        // A busy DSI link can miss several 12 ms slots. Only retry a
        // deferred command here. Do not speed up key repeat or touch.
        if(now<keysDue){
            dropDarkRequest();
            if(!hasRequest()){apply(now);publish();}
            return;
        }
        keysDue=now+12;
        if(!started){
            if(!gDpu.live || !flips)return;
            // Firmware, power and sound can start without a pointing device.
            // Keep the blanking path gated on pairing so wake still works.
            hes_daily_start();
            if(!hes_hid_was_paired())return;
            if(!hes_try_spmi())return;
            online=attach();
            hes_leave_spmi();
            started=true;
            bus.runtime=true;
            bool ready=te==Dsi[0]+0x214 && !monitor && bus.open();
            log3("DAILY",ready,online,apid);
            if(!online){detach();reconnect=now+1000;}
            publish();
        }
        if(sent && (!release || !--release) && hes_send_buttons(0))sent=false;
        if(!online && reconnect && now>=reconnect && hes_try_spmi()){
            online=attach();
            hes_leave_spmi();
            if(!online){detach();reconnect=now+5000;}
            else{keys={};keyFailures=0;reconnect=0;log3("KEYBACK",apid,0,0);}
        }
        if(online && hes_try_spmi()){
            uint8_t v=0;
            const unsigned pin=rd(gpio.va,4);
            const bool owner=pin!=~0u && valid(apid);
            bool denied=false;
            const bool read=owner && readPon((volatile uint32_t *)obs.va,0x10,v,&denied);
            hes_leave_spmi();
            if(read){
                keyFailures=0;
                request(keys.sample(hes::buttons(v,pin&1,true),now,light.dark),now);
            }else if(!owner || denied || ++keyFailures>=4){
                log3("KEYSTOP",apid,pin,denied?~0u:keyFailures);
                detach();reconnect=now+(owner && !denied?1000:5000);
                if(light.dark)request(hes::Wake,now);
            }
        }
        unsigned cmd=__atomic_exchange_n(&hes_panel_request,0u,__ATOMIC_ACQ_REL);
        if(cmd && bus.host.va && !light.dark){
            // Touch no longer wakes the panel. A software blank must have
            // a working PON key path, including after KEYSTOP.
            if(cmd==HesBlank){
                if(online)request(hes::Blank,now);
            }
            else if(cmd<=1+HesMaxLevel){
                light.select((cmd-1)*256);
                schedule(now,120);
            }else if((cmd&hes::fineTag) && (cmd&65535u)<=hes::maxLight){
                unsigned ms=(cmd>>16)&1023;
                light.select(cmd&65535u);
                schedule(now,ms<72?72:ms);
                fine=true;
            }
        }
        apply(now);
        publish();
    }
    // Four-millisecond polling can repeatedly miss the narrow command
    // window at 165 Hz. Only retry faster for a pending blank or wake.
    // Keep normal key sampling and manual brightness pacing unchanged.
    bool urgent()const{return retry && (light.dark || blankIssued || powerStart);}
    unsigned delay() const {return urgent()?1:retry?4:12;}
};
static DailyIO daily{};
