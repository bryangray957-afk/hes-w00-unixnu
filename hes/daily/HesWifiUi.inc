// Apple80211 control-plane diagnostics. Only scalar counts reach USB.
// Network names, hardware addresses, request data and keys stay out of it.
struct UiCounter {
    unsigned value=0;
    void add(){__atomic_add_fetch(&value,1u,__ATOMIC_RELAXED);}
    unsigned get()const{
        unsigned v=__atomic_load_n(&value,__ATOMIC_RELAXED);
        return v>99999999u?99999999u:v;
    }
};
struct WifiUi {
    UiCounter opens,clients,ioctls,states,current,found,eventsFailed;
    UiCounter requests,failed,cached,air,completed,results,expired,ends,timeouts;
    UiCounter refreshed,refreshErrors,cacheEvents,readErrors;
    UiCounter shared,linkedScans,replayed,ssidReads,bssidReads,shortRows;
    unsigned refreshLink=0;
    // 1 requested, 2 an auto-join survey has just completed. An open
    // arriving before the periodic handoff must not discard that survey.
    unsigned refreshPending=0;
    void askRefresh(){
        unsigned idle=0;
        __atomic_compare_exchange_n(&refreshPending,&idle,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
    uint32_t connection=0;
    void connected(){
        // Only the radio callback publishes an association, before notifying
        // clients. ID zero is reserved for a disconnected station.
        uint32_t next=__atomic_load_n(&connection,__ATOMIC_RELAXED)+1u;
        __atomic_store_n(&connection,next?next:1u,__ATOMIC_RELEASE);
    }
    uint32_t id()const{return __atomic_load_n(&connection,__ATOMIC_ACQUIRE);}
    void request(bool client,int type,int rc,unsigned bytes=0){
        (client?clients:ioctls).add();
        switch(type){
        case kState: states.add();break;
        case kSsid: if(!rc)ssidReads.add();break;
        case kBssid: if(!rc)bssidReads.add();break;
        case kCurrentNetwork: current.add();if(!rc){
            found.add();if(bytes<SHENG_WIFI_SCAN_RESULT_BYTES)shortRows.add();
        }break;
        case kScanReq:case kScanReqMultiple: requests.add();if(rc)failed.add();break;
        case kScanResult: if(!rc)results.add();else if(rc==EIO)ends.add();else readErrors.add();break;
        }
    }
    void snapshot(unsigned second)const{
        char line[128];
        // Keep the two cumulative snapshots out of the NET/RATE burst.
        if(second%15==3){
            snprintf(line,sizeof line,"MARK DAILY WLANUI %u %u %u %u %u %u %u",
                     opens.get(),clients.get(),ioctls.get(),states.get(),current.get(),
                     found.get(),eventsFailed.get());
        }else if(second%15==4){
            snprintf(line,sizeof line,"MARK DAILY SCAN %u %u %u %u %u %u %u %u",
                     requests.get(),failed.get(),cached.get(),air.get(),completed.get(),
                     results.get(),expired.get(),ends.get());
        }else if(second%15==5 && timeouts.get()){
            snprintf(line,sizeof line,"MARK DAILY SCANWAIT %u",timeouts.get());
        }else if(second%15==6 && (opens.get() || requests.get())){
            snprintf(line,sizeof line,"MARK DAILY REFRESH %u %u %u %u",
                     refreshed.get(),refreshErrors.get(),cacheEvents.get(),readErrors.get());
        }else if(second%15==7 && shared.get()){
            snprintf(line,sizeof line,"MARK DAILY SHARED %u",shared.get());
        }else if(second%15==8 && opens.get()){
            snprintf(line,sizeof line,"MARK DAILY WLANLINK %u %u %u %u %u",
                     linkedScans.get(),replayed.get(),ssidReads.get(),bssidReads.get(),shortRows.get());
        }else return;
        hes_record(line);
    }
};
WifiUi hesUi{};
