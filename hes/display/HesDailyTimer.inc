    // A key scan, independent of the vsync clock and swap path. Use the
    // existing primary display gate to serialize DSI writes with flips.
    IOTimerEventSource *hesKeyTimer=nullptr;
#ifdef HES_BLANK_PACE
    HesBlankPace hesBlank{};
    static uint64_t hesBlankMs(){
        uint64_t ns=0;
        absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
        return ns/1000000ull;
    }
#endif
    static void hesKeyFired(OSObject *owner,IOTimerEventSource *source){
        auto *d=static_cast<NativeLegacyDisplay *>(owner);
        if(d->hesKeyTimer!=source)return;
        const unsigned delay=hes_daily_tick();
        const bool armed=source->setTimeoutMS(delay)==kIOReturnSuccess;
        if(!armed)hes_daily_stop();
#ifdef HES_BLANK_PACE
        const bool hidden=armed && __atomic_load_n(&hes_panel_blanked,__ATOMIC_ACQUIRE);
        if(d->hesBlank.tick(hidden,hesBlankMs()))d->kickSwapQueue();
#endif
    }
    void hesStartDaily(IOWorkLoop *loop){
        if(!primary || hesKeyTimer)return;
        auto *s=IOTimerEventSource::timerEventSource(this,&NativeLegacyDisplay::hesKeyFired);
        if(!s)return;
        if(loop->addEventSource(s)!=kIOReturnSuccess){s->release();return;}
        hesKeyTimer=s;
        if(s->setTimeoutMS(500)!=kIOReturnSuccess)hesStopDaily();
    }
    void hesStopDaily(){
        if(!hesKeyTimer)return;
        hesKeyTimer->cancelTimeout();
        if(auto *loop=getWorkLoop())loop->removeEventSource(hesKeyTimer);
        OSSafeReleaseNULL(hesKeyTimer);
        hes_daily_stop();
    }
