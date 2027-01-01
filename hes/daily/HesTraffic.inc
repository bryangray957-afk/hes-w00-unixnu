    // Run in the existing one-second traffic worker. No packet capture.
    static HesTraffic rate;
    static hes::Recovery retry;
    static unsigned prevState=~0u, prevRx=0,prevTx=0;
    struct ifnet_stats_param bytes{};
    const bool linked=st.state==NW_STA_UP;
    // A short loss can precede the supplicant's next active session.
    // Retire the old episode before starting a single bounded worker.
    if(retry.poll(__atomic_load_n(&hesJoinArmed,__ATOMIC_ACQUIRE),linked,
                  st.state==NW_STA_IDLE && !__atomic_load_n(&gJoinPending,__ATOMIC_ACQUIRE),
                  __atomic_load_n(&gUserJoin,__ATOMIC_ACQUIRE),
                  __atomic_load_n(&hesJoinRunning,__ATOMIC_ACQUIRE)) &&
       __atomic_exchange_n(&hesJoinArmed,false,__ATOMIC_ACQ_REL)){
        thread_t t=nullptr;
        if(kernel_thread_start(autoJoin,nullptr,&t)==KERN_SUCCESS){
            thread_deallocate(t);
            hesJoinEvent(5,int(retry.cycles));
        }else{
            __atomic_store_n(&hesJoinArmed,true,__ATOMIC_RELEASE);
            hesJoinEvent(6,0);
        }
    }
    const bool sampled=linked && !ifnet_stat(gIf,&bytes);
    const bool valid=rate.update(sampled,continuous_ms(),bytes.bytes_in,bytes.bytes_out);
    __atomic_store_n(&hes_net_rate[0],valid?rate.down:~0u,__ATOMIC_RELEASE);
    __atomic_store_n(&hes_net_rate[1],valid?rate.up:~0u,__ATOMIC_RELEASE);
    __atomic_store_n(&hes_net_rate[2],linked?st.freq_mhz:0u,__ATOMIC_RELEASE);
    __atomic_store_n(&hes_net_rate[3],linked?unsigned(int(st.signal_dbm)):0u,__ATOMIC_RELEASE);
    __atomic_store_n(&hes_net_rate[4],linked?st.tx_rate_100kbps:0u,__ATOMIC_RELEASE);
    const unsigned rxDrop=gRxErrors+gRxNoBuffer;
    const unsigned txDrop=gTxRefused;
    if(prevState!=st.state || second%30==0 || (second%5==0 &&
        (rate.down>=100 || rate.up>=100 || prevRx!=rxDrop || prevTx!=txDrop))){
        char note[96];
        snprintf(note,sizeof note,"MARK DAILY NET %u %d %u %d %u %u %u %u",
                 st.state,int(st.result),linked?st.freq_mhz:0u,linked?int(st.signal_dbm):0,
                 linked?st.tx_rate_100kbps:0u,unsigned(st.bw_code),unsigned(st.nss),unsigned(st.phy_mode));
        hes_record(note);
        if(valid){
            snprintf(note,sizeof note,"MARK DAILY RATE %u %u %u %u %u %u",
                     rate.down,rate.up,rxDrop,txDrop,gRxBatches,gRxLargestBatch);
            hes_record(note);
        }
        prevState=st.state;prevRx=rxDrop;prevTx=txDrop;
    }
