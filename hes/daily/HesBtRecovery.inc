// The TTY, published radio, MMIO mappings and interrupt belong to hesFront.
// Keep them across resets, including when a reader is blocked in open().
static void btState(hes::BtOwner owner){
    __atomic_store_n(hes_bt_recovery,unsigned(owner),__ATOMIC_RELEASE);
}
static bool btIsolate(BtCtx *b,unsigned stage){
    bool idle=true;
    if(b->engine){
        const auto port=b->se.va;
        wr32(port,kGeniSeIrqEn,0u);
        idle=hes::btQuiesce([&](unsigned off){return rd32(port,off);},
            [&](unsigned off,unsigned v){wr32(port,off,v);},
            [](unsigned us){IODelay(us);});
        if(idle){
            wr32(port,kGeniMIrqClr,0xffffffffu);
            wr32(port,kGeniSIrqClr,0xffffffffu);
            (void)uartRxDiscardMs(port,2);
            b->engine=false;
        }
    }
    // Only the isolated BT_EN line. A failed shared-rail vote or a
    // failed initial assertion must not change any other radio.
    if(stage>=6 && iceland_wcn_bt_reset && iceland_wcn_bt_reset(false))idle=false;
    b->fwLoaded=b->uartReady=b->rtsPaused=false;
    b->activeBaud=115200u;
    b->rxHead=b->rxLen=b->rxSynthRem=0;
    const bool enable=b->le.enabled,fast=b->le.fastInterval;
    memset(&b->le,0,sizeof(b->le));
    b->le.enabled=enable;
    b->le.fastInterval=fast;
    observedBt.controllerDown();
    return idle;
}
void btWorker(void *arg, wait_result_t) {
    const unsigned mode=unsigned(reinterpret_cast<uintptr_t>(arg));
    BtCtx *b=hesFront;
    if(!b){btState(hes::Blocked);btFailed(1);thread_terminate(current_thread());return;}
    bool cold=true,failed=false;
    unsigned attempts=0;
    for(;;){
        btState(hes::Starting);
        __atomic_add_fetch(hes_bt_recovery+1,1u,__ATOMIC_RELAXED);
        native_bt_stats[0]=1u;
        native_bt_stats[1]=0;native_bt_stats[3]=0;
        native_bt_stats[14]=0;native_bt_stats[15]=0;
        unsigned stage=btBringUp(b,mode,cold);
        cold=false;
        if(!stage){
            if(failed)__atomic_add_fetch(hes_bt_recovery+3,1u,__ATOMIC_RELAXED);
            native_bt_stats[1]=0;
            __atomic_store_n(&native_bt_stats[0],3u,__ATOMIC_RELEASE);
            btState(hes::Online);
            qbt_transport_boot_result(0,"hamilton",b->activeBaud);
            stage=btServe(b);
            __atomic_add_fetch(hes_bt_recovery+5,1u,__ATOMIC_RELAXED);
        }
        failed=true;
        __atomic_store_n(hes_bt_recovery+4,stage,__ATOMIC_RELEASE);
        bool safe=btIsolate(b,stage);
        const bool mismatch=native_bt_stats[15]==7;
        const unsigned delay=hes::btRetryMs(stage,attempts,safe,mismatch);
        if(delay){
            ++attempts;
            __atomic_add_fetch(hes_bt_recovery+2,1u,__ATOMIC_RELAXED);
            IOSleep(delay);
            continue;
        }
        // Release blocked callers with the actual failure before waiting
        // for a new power request. If the serial engine is still active,
        // the next request must quiesce it first. Keep identity failures
        // latched instead of exposing an unrelated controller.
        do{
            __atomic_store_n(&b->powerReq,0,__ATOMIC_RELEASE);
            btState(mismatch?hes::Blocked:hes::Offline);
            btFailed(stage);
            if(mismatch){thread_terminate(current_thread());return;}
            while(__atomic_exchange_n(&b->powerReq,0,__ATOMIC_ACQ_REL)<=0)btWaitMs(b,30000);
            if(!safe)safe=btIsolate(b,stage);
        }while(!safe);
        attempts=0;
        IOSleep(150);
    }
}
