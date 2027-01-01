// Workloop dedicated to GPR playback. Avoid doing any bus access from HAL
// threads. Never unmute the amps before the DSP accepts the first period.
static hes::pcm::Launch speakerLaunch{};
static bool publishAudio(AudioCtx *a){
    void *handle=nullptr;
    for(unsigned n=0;n<4 && !handle;++n){
        if(n)IOSleep(50u<<(n-1));
        handle=OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    }
    if(!handle)return false;
    // These constructors and postModLoad are strictly once per boot.
    native_audio_service_static_init();
    if(OSMetaClass::postModLoad(handle))return false;
    gAudio=a;
    return hes::pcm::publish([&](){
        if(!__atomic_load_n(&a->adspUp,__ATOMIC_ACQUIRE))return 0;
        sheng_audio_service_start();
        return int(native_audio_service[0]);
    },[](unsigned ms){IOSleep(ms);});
}
// Keep the callbacks alive from the first GLINK poll. Only the service
// thread registers the client, before it starts the ADSP boot worker.
static AudioCtx *pendingAudio;
static bool registerAudio(){
    if(pendingAudio)return true;
    auto *a=static_cast<AudioCtx *>(IOMalloc(sizeof(AudioCtx)));
    if(!a){soundLog(-1);return false;}
    memset(a,0,sizeof *a);
    a->rxSpin=IOSimpleLockAlloc();
    if(a->rxSpin){
        ShengAdspClient client={onAdspState,onAdspRx};
        a->glinkCh=sheng_adsp_channel("adsp_apps",512,20,1,&client,a);
    }
    if(!a->glinkCh){
        soundLog(a->rxSpin?-2:-1);
        if(a->rxSpin)IOSimpleLockFree(a->rxSpin);
        IOFree(a,sizeof *a);
        return false;
    }
    pendingAudio=a;
    return true;
}
static void serveAudio(AudioCtx *a){
    for(unsigned i=0;i<300 && !__atomic_load_n(&a->adspUp,__ATOMIC_ACQUIRE);i++)IOSleep(50);
    if(!__atomic_load_n(&a->adspUp,__ATOMIC_ACQUIRE) || !dspReady(a) ||
       !__atomic_load_n(&a->adspUp,__ATOMIC_ACQUIRE)){
        soundLog(-3,a->adspUp,native_audio_stats[1]);
        speakerLaunch.release();
        return;
    }
    speakerLaunch.commit();
    if(!configureAudioSmmuBypass() || !allocateRings(a)){soundLog(-4);return;}
    AmpBus bus{a};
    fs19::Pair<AmpBus> pair{bus};
    const auto online=[&](){return __atomic_load_n(&a->adspUp,__ATOMIC_ACQUIRE)!=0;};
    bool speaker=bus.coldStart(pair,online,[](bool opened,unsigned op,unsigned result){
        if(!opened){soundLog(-15);return;}
        native_audio_stats[5]=int32_t(op);
        native_audio_stats[6]=int32_t(result);
        soundLog(-16,op,result);
    });
    if(!online()){if(speaker)pair.abort();soundLog(-21);return;}
    bool codecSafe=true;
    if(speaker && !openSpeakerGraph(a,bus,codecSafe)){pair.abort();speaker=false;}
    if(!speaker)__atomic_store_n(&a->ctl->state,0u,__ATOMIC_RELEASE);
    __atomic_store_n(&a->graphReady,speaker,__ATOMIC_RELEASE);
#if HES_MIC_INPUT
    // DisplayPort uses its own endpoint. A missing I2S amplifier must not
    // prevent the audio server from finding a working monitor output.
    prepareDpa(a);
    // An unavailable I2C amp doesn't own the mic's codec. If speaker
    // setup left the DSP in an uncertain state, isolate the mic as well.
    if(codecSafe)prepareInput(a,speaker);
    else inputLog(-23);
#else
    if(!speaker)return;
#endif
    if(!publishAudio(a)){if(speaker)pair.abort();soundLog(-17);return;}
    if(!speaker)return;
    soundLog(20,kRate,kChannels);
    uint64_t checkAt=0,completion=0;
    bool firstDone=false;
    for(;;){
        const auto seen=audioSeen(a);
        bool requested=(__atomic_load_n(&a->want,__ATOMIC_ACQUIRE)&ShengAudioOutputRunning)!=0;
        if(!__atomic_load_n(&a->adspUp,__ATOMIC_ACQUIRE)){soundLog(-21);break;}
        if(requested){
            a->stopAsked=0;
            if(!a->running){
                if(!pair.present && (!bus.open() || !pair.init())){soundLog(-22);break;}
                startOutput(a);
                if(!a->running || a->inFlight!=hes::pcm::warmup){soundLog(-23,a->running,a->inFlight);break;}
                completion=nowMs();
                checkAt=completion+500;
                firstDone=false;
                soundLog(21,a->inFlight,native_audio_stats[4]);
            }
        }else if(a->running){
            if(!a->stopAsked)a->stopAsked=nowMs();
            if(nowMs()-a->stopAsked>=kKeepMs){
                if(!pair.stop()){soundLog(-24);break;}
                stopOutput(a);
                if(!__atomic_load_n(&a->graphReady,__ATOMIC_ACQUIRE)){soundLog(-29);break;}
                a->stopAsked=0;
                soundLog(23,native_audio_stats[5],native_audio_service[7]&65535);
            }
        }
        if(a->running){
            if(nowMs()>completion+500){soundLog(-25,native_audio_stats[5],a->inFlight);break;}
            if(pair.playing && nowMs()>=checkAt){
                if(!pair.check()){soundLog(-26);break;}
                checkAt=nowMs()+2000;
            }
        }
        ArAnswer ans{};
        if(nextAnswer(a,ans,0)){
            if(a->running && playbackReply(a,ans)){
                bool silent=false;
                if(!a->playback.complete(ans.token,&silent))continue;
                if(ans.status){soundLog(-27,ans.status,ans.token);break;}
                completion=nowMs();
                // The DSP has accepted a buffer from this run. Keep both
                // channels off if output stopped while waiting for the ACK.
                if(!__atomic_load_n(&a->adspUp,__ATOMIC_ACQUIRE)){soundLog(-21);break;}
                if(!pair.playing && (__atomic_load_n(&a->want,__ATOMIC_ACQUIRE)&ShengAudioOutputRunning) &&
                   !pair.start()){soundLog(-23,a->running,a->inFlight);break;}
                if(silent){
                    // Warmup has its own DMA tickets, never advances the HAL timeline.
                    --a->inFlight;
                    while(a->inFlight<kInFlight && submitPeriod(a,a->nextPeriod))++a->nextPeriod;
                }else handleAnswer(a,ans);
                if(!a->inFlight){soundLog(-28);break;}
                if(!firstDone){firstDone=true;soundLog(22,native_audio_stats[5],a->inFlight);}
            }
        }else waitPlayback(a,seen,a->running?15:100);
    }
    // No silent retry loop on a hardware fault. The HAL's mapping remains
    // valid through shutdown, but further starts must report not-ready.
    pair.abort();
    if(a->running)stopOutput(a);
    __atomic_store_n(&a->graphReady,false,__ATOMIC_RELEASE);
    __atomic_store_n(&a->ctl->state,0u,__ATOMIC_RELEASE);
}
void audioWorker(void *arg,wait_result_t){
    serveAudio(static_cast<AudioCtx *>(arg));
    // GLINK keeps the callback context for this boot even if the sound DSP fails.
    thread_terminate(current_thread());
}
