// Each attempt owns its profile only until the association completes.
// A UI join, disconnect or power-off cancels the saved association.
void autoJoin(void *,wait_result_t){
    if(__atomic_exchange_n(&hesJoinRunning,true,__ATOMIC_ACQ_REL)){
        thread_terminate(current_thread());return;
    }
    hes::Network profiles[2]{};
    void *h=nullptr;
    uint64_t size=0;
    unsigned available=0;
    if(!sheng_fw_open("/private/var/firmware/kiwi/hes-join.bin",&h,&size) && h){
        if((size==sizeof profiles[0] || size==sizeof profiles) && !sheng_fw_read(h,0,profiles,size)){
            if(profiles[0].valid())available|=1;
            if(size==sizeof profiles && profiles[1].valid())available|=2;
        }
        sheng_fw_close(h);
    }
#ifdef HES_M6_WIFI
    hes::mergeSaved(profiles,available,hes_read_saved_wifi);
#endif
    // A newly saved credential for the same SSID replaces the original.
    if(available==3 && hes::sameNetwork(profiles[0],profiles[1]))available=2;
    auto publish=[](unsigned status){
        __atomic_store_n(&hes_join_state,status,__ATOMIC_RELEASE);
    };
    unsigned attempts[2]{},delay=0,active=0,last=2;
    unsigned result=available?HesJoinTimeout:HesJoinInvalid;
    if(available)publish(HesJoinWait);
    for(unsigned round=0;available && round<180 && active<75;round++){
        IOSleep(1000);
        if(__atomic_load_n(&gUserJoin,__ATOMIC_ACQUIRE)){result=HesJoinIdle;break;}
        // The radio's diagnostic counters update less often than its
        // session. Query the actual control channel while it comes up.
        nw_control_stats cs{};
        nw_wifi_control_stats_get(&cs);
        if(!cs.active_session)continue;
        active++;
        nw_wifi_status st{};
        nw_wifi_status_get(&st);
        if(st.state==NW_STA_UP){
            if((attempts[0] || attempts[1]) && !__atomic_load_n(&gUserJoin,__ATOMIC_ACQUIRE))
                __atomic_store_n(&hesJoinArmed,true,__ATOMIC_RELEASE);
            result=HesJoinIdle;break;
        }
        if(st.state==NW_STA_OFF || st.state>=NW_STA_AUTH || st.state==NW_STA_SCANNING)continue;
        if(last<2 && (st.result==NW_RES_BAD_KEY || st.result==NW_RES_UNSUPPORTED)){
            available&=~(1u<<last);
            last=2;
            if(!available){result=HesJoinRejected;break;}
            delay=round;
        }
        if(round<delay)continue;
        for(unsigned j=0;j<2;++j)if(attempts[j]>=3)available&=~(1u<<j);
        if(!available)break;
        unsigned selected=2;
        nw_bss_info b{},best{};
        for(int i=0,n=nw_wifi_bss_count();i<n;i++){
            if(nw_wifi_bss_get(i,&b) || b.age_ms>60000u)continue;
            for(unsigned j=0;j<2;++j){
                if(!(available&(1u<<j)) || !profiles[j].matches(b))continue;
                // Give the new network first choice, then prefer the
                // less-tried network. Compare RSSI only within one SSID.
                if(selected==2 || attempts[j]<attempts[selected] ||
                   (attempts[j]==attempts[selected] &&
                    (j>selected || (j==selected && b.signal_dbm>best.signal_dbm)))){
                    selected=j;
                    best=b;
                }
            }
        }
        // Only the last eligibility check and the radio enqueue share
        // gLock with the manual claimant. No sleep, file I/O, user copy
        // or wait for the station worker under this mutex.
        if(!gLock)break;
        {
            ScanGuard guard;
            if(!gPower || __atomic_load_n(&gUserJoin,__ATOMIC_ACQUIRE)){result=HesJoinIdle;break;}
            nw_wifi_status live{};nw_wifi_status_get(&live);
            if(live.state==NW_STA_OFF || live.state>=NW_STA_AUTH || live.state==NW_STA_SCANNING)continue;
            if(selected<2){
                auto &net=profiles[selected];
                gKeyed=true;
                gLinkSuppressed=false;
                gAssocResult=kAssocPending;
                gAssocModern=true;
                __atomic_store_n(&gJoinPending,true,__ATOMIC_RELEASE);
                // Select the protected BSS that actually matched. A stronger
                // open AP advertising the same SSID must not be selected.
                int rc=nw_wifi_connect(net.ssid,net.length,best.bssid,net.key,sizeof net.key);
                ++attempts[selected];
                last=rc?2:selected;
                if(!rc){publish(HesJoinAuth);}
                else{
                    gAssocResult=kAssocFailed;
                    __atomic_store_n(&gJoinPending,false,__ATOMIC_RELEASE);
                }
                delay=round+10;
            }else{
                publish(HesJoinSearch);
                nw_wifi_scan(nullptr,0);
                delay=round+8;
            }
        }
        sheng_wifi_wake();
    }
    for(auto &p:profiles)p.clear();
    publish(result);
    __atomic_store_n(&hesJoinRunning,false,__ATOMIC_RELEASE);
    thread_terminate(current_thread());
}
