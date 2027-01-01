// Adapted from BaldurWireless wuji_wifi_scan_plan. Keep HES's 20 s
// per-channel history and the real Ath12k timeout. Only requesting threads
// and the callout take gLock. The radio callbacks never wait for that lock.
extern "C" unsigned hes_panel_dark;
struct ScanGuard {
    ScanGuard(){lck_mtx_lock(gLock);}
    ~ScanGuard(){lck_mtx_unlock(gLock);}
};
thread_call_t gCachedScan;
unsigned resetAir;
unsigned scanCacheReady;
constexpr unsigned cacheFastMs=50,cacheCooldownMs=1500,radioWatchMs=21000;
constexpr unsigned scanAir=1,scanCache=2;
uint64_t scanDue; // continuous ms, protected by gLock
unsigned scanGeneration; // gLock, low two bits reserved for request kind
uint64_t lastRadioScan; // gLock, shared with explicit surveys
uint64_t cacheReadUntil; // refreshed by each successful result request

bool cache_reader(uint64_t now){
    const auto until=__atomic_load_n(&cacheReadUntil,__ATOMIC_ACQUIRE);
    return until && now<until;
}

// No client-supplied pointers or SSIDs are saved here. A legacy ioctl and
// an IO80211 API connection can enumerate concurrently. Let each process
// finish its own walk, even when a cache request from a peer completes.
// gLock protects readers. The radio callback publishes only a new epoch.
struct SurveyReader {
    uint64_t until;
    unsigned epoch,index;
    int pid;
    bool kernel;
};
static SurveyReader surveyReaders[16];
static unsigned surveyEpoch;
static void survey_renew(){
    __atomic_fetch_add(&surveyEpoch,1u,__ATOMIC_ACQ_REL);
    __atomic_store_n(&cacheReadUntil,0ull,__ATOMIC_RELEASE);
}
static void survey_restart(bool kernel){
    int pid=proc_selfpid();
    for(auto &r:surveyReaders)if(r.pid==pid && r.kernel==kernel)r.until=0;
}
static int next_bss(bool kernel,nw_bss_info &out){
    if(!gLock)return ENOMEM;
    int pid=proc_selfpid();
    ScanGuard guard;
    if(!gPower)return ENETDOWN;
    const unsigned epoch=__atomic_load_n(&surveyEpoch,__ATOMIC_ACQUIRE);
    const auto now=continuous_ms();
    SurveyReader *reader=nullptr,*freeSlot=nullptr;
    for(auto &r:surveyReaders){
        if(r.epoch!=epoch || r.until<=now){freeSlot=&r;continue;}
        if(r.pid==pid && r.kernel==kernel){reader=&r;break;}
    }
    if(!reader){
        if(!freeSlot)return EBUSY;
        *freeSlot={0,epoch,0,pid,kernel};
        reader=freeSlot;
    }
    const int count=nw_wifi_bss_count();
    int rc=EIO; // Apple80211 end of list
    while(count>0 && reader->index<unsigned(count)){
        if(nw_wifi_bss_get(int(reader->index++),&out))break;
        if(sheng_wifi_held_stale(out.age_ms)){hesUi.expired.add();continue;}
        const auto *addr=out.bssid;
        if(out.ssid_len>sizeof out.ssid || (addr[0]&1u) ||
           !(addr[0]|addr[1]|addr[2]|addr[3]|addr[4]|addr[5]))continue;
        if(epoch==__atomic_load_n(&surveyEpoch,__ATOMIC_ACQUIRE))rc=0;
        break;
    }
    reader->until=rc?0:now+3000u;
    uint64_t pending=0;
    for(const auto &r:surveyReaders)
        if(r.epoch==epoch && r.until>pending)pending=r.until;
    __atomic_store_n(&cacheReadUntil,pending,__ATOMIC_RELEASE);
    return rc;
}

// BaldurWireless cancelPendingScan. HES can complete synchronously under
// gLock, so take the ticket atomically and let an old timer see no owner.
bool reset_scan_policy(){
    __atomic_store_n(&scanCacheReady,0u,__ATOMIC_RELEASE);
    __atomic_store_n(&resetAir,1u,__ATOMIC_RELEASE);
    __atomic_store_n(&hesUi.refreshPending,0u,__ATOMIC_RELEASE);
    const bool pending=__atomic_exchange_n(&gScanning,0u,__ATOMIC_ACQ_REL)!=0;
    survey_renew();
    return pending;
}
bool finish_scan(unsigned expected){
    if(!expected || !__atomic_compare_exchange_n(&gScanning,&expected,0u,false,
                                                  __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return false;
    if((expected&3u)==scanAir)survey_renew();
    return true;
}
void on_scan_done(int success){
    __atomic_store_n(&scanCacheReady,0u,__ATOMIC_RELEASE);
    // A background join survey can finish without a pending UI request.
    // It cannot complete a later cached response or a cancelled request.
    unsigned pending=__atomic_load_n(&gScanning,__ATOMIC_ACQUIRE);
    if(success && !pending && __atomic_load_n(&hesJoinRunning,__ATOMIC_ACQUIRE)){
        // The callback can run synchronously under gLock. Only transfer
        // demand already present at scan completion. No radio or BSS calls.
        unsigned wanted=1;
        __atomic_compare_exchange_n(&hesUi.refreshPending,&wanted,2u,false,
                                    __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
        return;
    }
    if((pending&3u)!=scanAir || !finish_scan(pending))return;
    if(success){
        hesUi.completed.add();
        __atomic_store_n(&scanCacheReady,pending,__ATOMIC_RELEASE);
    }else{
        // A rejected/timed-out survey cannot renew the wildcard cache.
        // gAir belongs to request_scan, which may already hold gLock.
        __atomic_store_n(&resetAir,1u,__ATOMIC_RELEASE);
    }
    if(gPower)post_event(kEvScanDone,nullptr,0);
}
void on_scan_cache_updated(){
    // Ath12k sends this after scan_done only for a changed held BSS.
    // Ignore cancelled, failed, duplicate and unrelated join callbacks.
    if(__atomic_exchange_n(&scanCacheReady,0u,__ATOMIC_ACQ_REL) && gPower)
        post_event(kEvScanCacheUpdated,nullptr,0);
}
void scan_arm(unsigned ms){
    uint64_t deadline;
    clock_interval_to_deadline(ms,kMillisecondScale,&deadline);
    thread_call_enter_delayed(gCachedScan,deadline);
}
void cached_scan_done(thread_call_param_t,thread_call_param_t){
    bool notify=false;
    {
        ScanGuard guard;
        unsigned pending=__atomic_load_n(&gScanning,__ATOMIC_ACQUIRE);
        if(!pending)return;
        const uint64_t now=continuous_ms();
        // A previous deadline can race a newer request or a reset.
        if(now<scanDue){scan_arm(unsigned(scanDue-now));return;}
        if(!finish_scan(pending))return;
        if((pending&3u)==scanAir){
            // Ath12k itself times out at 20 s. Release a missed UI event,
            // without claiming the radio completed or cancelling a join.
            gAir={};
            hesUi.timeouts.add();
        }else{
            // Cursor zero can mean either "done" or "not yet started".
            // Give the client a short opportunity to begin. EIO releases
            // the hold earlier. Readers renew it for each result so that
            // closing the menu mid-list cannot block refresh indefinitely.
            __atomic_store_n(&cacheReadUntil,now+3000u,__ATOMIC_RELEASE);
            hesUi.cacheEvents.add();
        }
        notify=gPower;
    }
    if(notify && gPower)post_event(kEvScanDone,nullptr,0);
}
bool fresh_network(const nw_wifi_status &st,bool &neighbor){
    nw_bss_info b{};
    bool held=false;
    neighbor=false;
    for(int i=0,n=nw_wifi_bss_count();i<n;++i){
        if(nw_wifi_bss_get(i,&b) || sheng_wifi_held_stale(b.age_ms))continue;
        held=true;
        if(st.state!=NW_STA_UP || memcmp(b.bssid,st.bssid,6)){neighbor=true;break;}
    }
    return held;
}
// A client attaching after the boot join has missed the SSID, BSSID and
// link notifications. Only the existing telemetry worker calls this. Coalesce
// opens and never replay a completed association, change the generation or
// reconfigure the IP link. Recheck the station after reading the request.
void refresh_link_events(){
    static uint32_t announced=0;
    const uint32_t wanted=__atomic_exchange_n(&hesUi.refreshLink,0u,__ATOMIC_ACQ_REL);
    if(!wanted || wanted==announced || wanted!=hesUi.id() || !gPower || gLinkSuppressed ||
       __atomic_load_n(&gJoinPending,__ATOMIC_ACQUIRE) || nw_wifi_teardown_pending())return;
    nw_wifi_status live{};
    nw_wifi_status_get(&live);
    if(live.state!=NW_STA_UP || !live.ssid_len || live.ssid_len>sizeof live.ssid ||
       (live.bssid[0]&1) || !(live.bssid[0]|live.bssid[1]|live.bssid[2]|
                            live.bssid[3]|live.bssid[4]|live.bssid[5]) ||
       !__atomic_load_n(&gLinkUpMs,__ATOMIC_ACQUIRE) || wanted!=hesUi.id() ||
       !gPower || gLinkSuppressed || nw_wifi_teardown_pending())return;
    announced=wanted;
    bssid_changed_event b{};b.reason=kBssidChangeLinkUpJoin;
    link_event link{};
    link.rssi=live.signal_dbm;link.noise=static_cast<uint16_t>(-95);
    if(live.signal_dbm>-95 && live.signal_dbm<0)link.snr=live.signal_dbm+95;
    post_event(kEvSsidChanged,nullptr,0);
    post_event(kEvBssidChanged,&b,sizeof b);
    if(wanted==hesUi.id() && gPower && !gLinkSuppressed &&
       __atomic_load_n(&gLinkUpMs,__ATOMIC_ACQUIRE) && !nw_wifi_teardown_pending()){
        post_event(kEvLinkChanged,&link,sizeof link);
        hesUi.replayed.add();
    }
}
int request_scan(const nw_wifi_status &st,uint32_t scanType,const uint8_t *ssid,
                 uint32_t length,uint32_t *mhz,unsigned count,bool refresh=false,bool kernel=false){
    if(!gLock || !gCachedScan)return ENOMEM;
    if(!mhz || count>SHENG_WIFI_SCAN_FREQUENCIES || length>32 || (length && !ssid))return EINVAL;
    ScanGuard guard;
    if(!gPower)return ENETDOWN;
    if(nw_wifi_teardown_pending())return EBUSY;
    if(__atomic_exchange_n(&resetAir,0u,__ATOMIC_ACQ_REL))gAir={};
    const uint64_t now=continuous_ms();
    const uint64_t up=__atomic_load_n(&gLinkUpMs,__ATOMIC_ACQUIRE);
    const uint64_t age=up && now>=up?now-up:0;
    if(refresh){
        nw_wifi_status live{};
        nw_wifi_status_get(&live);
        const bool settled=st.state==NW_STA_UP && up && age>=SHENG_WIFI_LINK_SETTLE_MS &&
            !gLinkSuppressed && hesUi.id() && !memcmp(live.bssid,st.bssid,6) &&
            up==__atomic_load_n(&gLinkUpMs,__ATOMIC_ACQUIRE);
        if(live.state!=st.state || (st.state!=NW_STA_IDLE && !settled) ||
           __atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE) ||
           __atomic_load_n(&gJoinPending,__ATOMIC_ACQUIRE) ||
           __atomic_load_n(&hesJoinRunning,__ATOMIC_ACQUIRE) ||
           __atomic_load_n(&gScanning,__ATOMIC_ACQUIRE) ||
           cache_reader(now) ||
           (lastRadioScan && (now<lastRadioScan || now-lastRadioScan<SHENG_WIFI_RESCAN_MS)))return EBUSY;
        // Claim demand only after the radio can accept it. Returning busy
        // leaves the existing one-second worker to retry. An intervening
        // abort or an auto-join completion wins over this stale request.
        unsigned expected=1;
        if(!__atomic_compare_exchange_n(&hesUi.refreshPending,&expected,0u,false,
                                         __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return EBUSY;
    }
    const auto link=st.state==NW_STA_UP?ShengWifiLinkUp:
                    st.state>=NW_STA_AUTH?ShengWifiLinkJoining:ShengWifiLinkNone;
    bool neighbor;
    const bool held=fresh_network(st,neighbor);
    // The joined BSS always has age 0. It alone cannot tell us whether
    // nearby networks were surveyed. Retain the per-channel rate limit.
    const bool dark=link==ShengWifiLinkUp && __atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE);
    const bool fast=!dark && scanType==kScanTypeCached && neighbor;
    const unsigned previous=__atomic_load_n(&gScanning,__ATOMIC_ACQUIRE);
    if(dark || fast || link==ShengWifiLinkJoining || (link==ShengWifiLinkUp && age<SHENG_WIFI_LINK_SETTLE_MS) ||
       !sheng_wifi_scan_on_air(&gAir,link,age,held,mhz,count,now)){
        hesUi.cached.add();
        if(!refresh && !dark && scanType==kScanTypeCached && link==ShengWifiLinkUp &&
           (previous&3u)!=scanAir)hesUi.askRefresh();
        // A cached request can start reading before the completion event.
        // A second client must not rewind an existing reader.
        if(!refresh)survey_restart(kernel);
        const unsigned delay=fast?cacheFastMs:cacheCooldownMs;
        // Never move an existing completion later. A true radio scan owns
        // its completion event even when another client asks for the cache.
        if((previous&3u)==scanAir || (previous && scanDue<=now+delay))return 0;
        scanGeneration+=4;
        unsigned expected=previous;
        if(!__atomic_compare_exchange_n(&gScanning,&expected,scanGeneration|scanCache,false,
                                         __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return EBUSY;
        scanDue=now+delay;
        scan_arm(delay);
        return 0;
    }
    const bool all=!count;
    if(all){
        const uint16_t *channels=nullptr;
        const size_t n=sheng_wifi_supported_frequencies(&channels);
        if(!n || !channels || n>SHENG_WIFI_SCAN_FREQUENCIES)return EINVAL;
        for(size_t i=0;i<n;++i)mhz[count++]=channels[i];
    }
    // Let the module merge targeted requests into an existing survey.
    // Publish before calling it since the completion can be synchronous.
    const bool merged=(previous&3u)==scanAir;
    scanGeneration+=4;
    const unsigned ticket=merged?previous:scanGeneration|scanAir;
    unsigned expected=previous;
    if(!__atomic_compare_exchange_n(&gScanning,&expected,ticket,false,
                                     __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return EBUSY;
    if(nw_wifi_scan_frequencies(length?ssid:nullptr,length,mhz,count)){
        expected=ticket;
        if(!merged)__atomic_compare_exchange_n(&gScanning,&expected,previous,false,
                                               __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
        return ENETDOWN;
    }
    if(!merged){
        lastRadioScan=now;
        hesUi.air.add();
        if(refresh && st.state==NW_STA_UP)hesUi.linkedScans.add();
        if(!length && !__atomic_load_n(&resetAir,__ATOMIC_ACQUIRE))
            sheng_wifi_air_mark(&gAir,mhz,all?0:count,now);
        if(__atomic_load_n(&gScanning,__ATOMIC_ACQUIRE)==ticket){
            scanDue=now+radioWatchMs;
            scan_arm(radioWatchMs);
        }
    }
    sheng_wifi_wake();
    return 0;
}

// A cache-only client can read the entire boot survey once, then only
// reopen the interface and ask for the current network. Keep the immediate
// cached response. On demand, use the normal ticket and completion path to
// refresh that list after the reader has reached EIO. No directed probes.
void refresh_idle_scan(const nw_wifi_status &st){
    if(!__atomic_load_n(&hesUi.refreshPending,__ATOMIC_ACQUIRE))return;
    if(!gPower || st.state==NW_STA_OFF ||
       __atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)){
        __atomic_store_n(&hesUi.refreshPending,0u,__ATOMIC_RELEASE);
        return;
    }
    if((st.state!=NW_STA_IDLE && st.state!=NW_STA_UP) ||
       __atomic_load_n(&gJoinPending,__ATOMIC_ACQUIRE) ||
       __atomic_load_n(&gScanning,__ATOMIC_ACQUIRE) ||
       cache_reader(continuous_ms()))return;
    // A boot survey may have finished just before the join. Keep the
    // pending demand through DHCP. The associated BSS always has age zero
    // so it cannot, by itself, satisfy a request for nearby networks.
    if(st.state==NW_STA_UP){
        unsigned shared=2;
        __atomic_compare_exchange_n(&hesUi.refreshPending,&shared,1u,false,
                                     __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }else if(__atomic_load_n(&hesUi.refreshPending,__ATOMIC_ACQUIRE)==2u && gLock){
        bool notify=false;
        {
            ScanGuard guard;
            nw_wifi_status live{};
            nw_wifi_status_get(&live);
            if(!gPower || live.state!=NW_STA_IDLE || nw_wifi_teardown_pending() ||
               __atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE) ||
               __atomic_load_n(&gScanning,__ATOMIC_ACQUIRE) ||
               __atomic_load_n(&gJoinPending,__ATOMIC_ACQUIRE) ||
               cache_reader(continuous_ms()))return;
            // Cancel/time-out acknowledgements can also call scan_done.
            // A recent held BSS is required before re-announcing results.
            nw_bss_info b{};
            bool recent=false;
            for(int i=0,n=nw_wifi_bss_count();i<n;++i)
                if(!nw_wifi_bss_get(i,&b) && b.age_ms<=5000){recent=true;break;}
            unsigned expected=2;
            if(!__atomic_compare_exchange_n(&hesUi.refreshPending,&expected,recent?0u:1u,
                                             false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return;
            notify=recent;
        }
        if(notify && gPower){
            hesUi.shared.add();
            post_event(kEvScanDone,nullptr,0);
            return;
        }
    }
    if(__atomic_load_n(&hesJoinRunning,__ATOMIC_ACQUIRE))return;
    if(!gLock || !gCachedScan){
        unsigned expected=1;
        if(__atomic_compare_exchange_n(&hesUi.refreshPending,&expected,0u,false,
                                        __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))hesUi.refreshErrors.add();
        return;
    }
    uint32_t mhz[SHENG_WIFI_SCAN_FREQUENCIES];
    int rc=request_scan(st,0,nullptr,0,mhz,0,true);
    if(!rc)hesUi.refreshed.add();
    else if(rc!=EBUSY)hesUi.refreshErrors.add();
}
