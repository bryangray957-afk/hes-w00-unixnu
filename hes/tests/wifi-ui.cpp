// Host-only replay of kernel + user-client Apple80211, no real packets.
#include <cassert>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <cerrno>
#include <vector>
#include "nw_abi.h"
#include "WifiScan.h"
#include "WifiLink.h"
#include "WifiScanResult.h"
#include "WifiScanPolicy.h"
#include "HesJoin.h"
#define SHENG_WIFI_ETHERNET 1
using ifnet_t=void *;
using IOReturn=int;
using wait_result_t=int;
using thread_call_param_t=void *;
using thread_call_t=void (*)(void*,void*);
unsigned hes_join_state=0;
uint8_t gMac[6]{};
static unsigned wakes,started,radioFreqs,delayed;
static int radioError;
static bool syncDone,tearingUp,carrier;
uint64_t stamp=12345,deadlineMs;
static nw_wifi_status station{};
static std::vector<nw_bss_info> seen;
void on_scan_done(int success);
extern "C" {
unsigned hes_panel_dark=0;
int nw_wifi_bss_get(int i,nw_bss_info *out){
    if(i<0 || size_t(i)>=seen.size())return EINVAL;
    *out=seen[i];return 0;
}
int nw_wifi_bss_count(){return int(seen.size());}
void nw_wifi_status_get(nw_wifi_status *s){*s=station;}
int nw_wifi_teardown_pending(){return tearingUp;}
void nw_wifi_disconnect(){station.state=NW_STA_IDLE;}
void nw_wifi_power(int on){station.state=on?NW_STA_IDLE:NW_STA_OFF;}
int nw_wifi_scan_frequencies(const uint8_t *,size_t,const uint32_t *f,size_t n){
    assert(f && n && n<=NW_WIFI_SCAN_FREQUENCIES_MAX);
    ++started;radioFreqs=unsigned(n);
    if(syncDone)on_scan_done(1);
    return radioError;
}
}
static void sheng_wifi_wake(){++wakes;}
static void sheng_ethernet_wifi_link(bool up){carrier=up;}
static void hes_record(const char *line){assert(strlen(line)<96);}
static void IOSleep(unsigned ms){stamp+=ms;}
static uint64_t mach_continuous_time(){return stamp*1000000;}
static uint64_t mach_absolute_time(){return mach_continuous_time();}
static void absolutetime_to_nanoseconds(uint64_t n,uint64_t *p){*p=n;}
constexpr unsigned kMillisecondScale=1000000,KEV_VENDOR_APPLE=1;
static void clock_interval_to_deadline(unsigned ms,unsigned unit,uint64_t *p){
    assert(unit==kMillisecondScale);*p=stamp+ms;
}
static void thread_call_enter_delayed(thread_call_t cb,uint64_t when){
    assert(cb);++delayed;deadlineMs=when;
}
static bool locked,*gLock=&locked;
static void lck_mtx_lock(bool *v){assert(!*v);*v=true;}
static void lck_mtx_unlock(bool *v){assert(*v);*v=false;}
struct kev_msg {
    unsigned vendor_code,kev_class,kev_subclass,event_code;
    struct {uint32_t data_length;void *data_ptr;} dv[2];
};
struct Event {unsigned code;std::vector<uint8_t> bytes;};
std::vector<Event> events;
static int sheng_kev_post(const kev_msg *msg){
    assert(msg->kev_class==6 && msg->kev_subclass==1 && msg->dv[0].data_length==16);
    assert(!strcmp((char*)msg->dv[0].data_ptr,"en0"));
    Event e{msg->event_code,{}};
    auto &a=msg->dv[1];auto *p=(uint8_t*)a.data_ptr;
    if(a.data_length)e.bytes.assign(p,p+a.data_length);
    events.push_back(e);return 0;
}
static void log(int,const char*,...){}
static void iceland_power_log(const char*,...){}
static int copyin(user_addr_t a,void *out,size_t n){memcpy(out,(const void*)a,n);return 0;}
static int copyout(const void *src,user_addr_t a,size_t n){memcpy((void*)a,src,n);return 0;}
static void *IOMallocData(size_t n){return malloc(n);}
static void IOFreeData(void *p,size_t){free(p);}
constexpr int kIOReturnVMError=EIO,kIOReturnSuccess=0,kIOReturnNoMemory=ENOMEM,kIOReturnBadArgument=EINVAL,kIOReturnNotPrivileged=EPERM;
struct IOMemoryDescriptor {
    unsigned getLength(){return 0;}
    unsigned readBytes(unsigned,void*,unsigned){assert(false);return 0;}
    unsigned writeBytes(unsigned,const void*,unsigned){assert(false);return 0;}
    int prepare(){assert(false);return EIO;}
    void complete(){assert(false);}
};
struct IOExternalMethodArguments {
    void *structureInput,*structureOutput;
    uint32_t structureInputSize,structureOutputSize,structureOutputDescriptorSize;
    IOMemoryDescriptor *structureInputDescriptor,*structureOutputDescriptor;
};
static int readerPid=101;
static int proc_selfpid(){return readerPid;}
#include "wifi-ui.inc"
uint32_t word(unsigned event,unsigned at){
    uint32_t value;
    const auto &v=events.at(event).bytes;
    assert(v.size()>=at+4);
    memcpy(&value,v.data()+at,4);return value;
}
int main(){
    Client client;
    auto io=[&](int type,void *out,uint32_t room,uint32_t sent=0,const void *in=nullptr){
        alignas(8) uint8_t bytes[Client::kInputSize]{};
        uint32_t code=in?SIOCSA80211:SIOCGA80211;
        memcpy(bytes,&code,4);memcpy(bytes+4,&sent,4);
        memcpy(bytes+Client::kRequestAt+16,&type,4);
        if(in && sent<=Client::kDataMax)memcpy(bytes+Client::kDataAt,in,sent);
        IOExternalMethodArguments args{bytes,out,sizeof bytes,room};
        return client.request(&args);
    };
    auto scalar=[&](int type){
        uint32_t n=~0u;assert(!io(type,&n,4));return n;
    };
    gCachedScan=cached_scan_done;
    station.state=NW_STA_UP;
    station.bssid[0]=2;station.ssid_len=3;memcpy(station.ssid,"lab",3);
    station.freq_mhz=5785;station.bw_code=NW_BW_80;station.signal_dbm=-46;
    station.mcs=5;station.phy_mode=NW_PHY_11AX;
    nw_bss_info current{};
    memcpy(current.bssid,station.bssid,6);current.freq_mhz=5785;
    current.ssid_len=3;memcpy(current.ssid,"lab",3);
    current.signal_dbm=-50;current.beacon_int=100;current.ie_len=2;
    nw_bss_info neighbor=current;
    neighbor.bssid[5]=3;neighbor.ssid[2]='c';neighbor.freq_mhz=2412;neighbor.age_ms=10;
    seen={current,neighbor};
    gJoinPending=true;gAssocModern=true;
    on_connect_done(NW_RES_OK);
    assert(carrier && !gJoinPending && gLinkUpMs==stamp && events.size()==4);
    assert(events[0].code==9 && events[0].bytes.size()==548 &&
           word(0,0x214)==kAssocOk && word(0,0x218)==1 &&
           !memcmp(events[0].bytes.data()+0x21c,station.bssid,6));
    assert(events[1].code==2 && events[2].code==3 && events[2].bytes.size()==28 &&
           word(2,24)==3 && events[3].code==4 && !word(3,0) && int(word(3,4))==-46);
    events.clear();iceland_wifi_menu_uc_opened();
    assert(scalar(kState)==4 && scalar(kAssociateResult)==kAssocOk && scalar(kMcs)==5);
    assert(events.size()==1 && events[0].code==55 && events[0].bytes.size()==0xf8 && word(0,8)==1);
    events.clear();
    assert(scalar(kConnectionId)==1);
    uint32_t id=0;
    assert(!io(kConnectionId,&id,4,4) && id==1);
    channels_info channels{};
    assert(!io(kChannelsInfo,&channels,sizeof channels) && channels.count>=37);
    scan_result row{};
    auto live=[&]{return io(kCurrentNetwork,&row,sizeof row);};
    assert(!live() && row.version==1 && row.ch.version==1 && row.ch.channel==157 &&
           row.ch.flags==sheng_wifi_channel_flags(5785,NW_BW_80) && row.rssi==-46 &&
           row.snr==49 && row.beacon_interval==100 && row.elements_length==2 &&
           row.timestamp==mach_continuous_time() && !memcmp(row.bssid,station.bssid,6));
    seen={neighbor};
    assert(!live() && row.ch.channel==157 && !row.elements_length && !row.beacon_interval &&
           row.ssid_length==3 && !memcmp(row.ssid,"lab",3) && !memcmp(row.bssid,station.bssid,6));
    station.state=NW_STA_ASSOC;assert(live()==ENOENT);
    station.state=NW_STA_UP;station.bssid[0]=0;assert(live()==ENOENT);
    station.bssid[0]=1;assert(live()==ENOENT);
    station.bssid[0]=2;station.freq_mhz=4901;assert(live()==ENOENT);
    station.freq_mhz=5785;station.ssid_len=33;assert(live()==ENOENT);
    station.ssid_len=3;
    uint8_t req[0x90]{};
    auto survey=[&](unsigned kind){
        req[0x34]=kind;
        return io(kScanReq,nullptr,0,sizeof req,req);
    };
    auto dispatch=[](){cached_scan_done(nullptr,nullptr);};
    assert(survey(3)==EPERM);
    client.administrator=true;
    assert(io(kProtocolCleanupComplete,nullptr,0,3,&id)==EINVAL);
    assert(!io(kProtocolCleanupComplete,nullptr,0,4,&id) && scalar(kConnectionId)==1);
    assert(io(kScanReq,nullptr,0,0x37,req)==EINVAL);
    req[16]=33;assert(survey(3)==EINVAL);req[16]=0;
    assert(io(kPower,nullptr,0,4,&id)==EINVAL && gPower);
    assert(io(kPower,nullptr,0,Client::kDataMax+1,&id)==EINVAL && gPower);
    seen={current,neighbor};
    assert(!survey(0) && !started && deadlineMs==stamp+1500);
    assert(!survey(3) && !started && deadlineMs==stamp+50 && delayed==2);
    assert(!survey(3) && !survey(0) && delayed==2);
    on_scan_done(1);assert(events.empty());
    stamp+=49;dispatch();assert(events.empty() && deadlineMs==stamp+1);
    ++stamp;dispatch();dispatch();
    assert(!gScanning && events.size()==1 && events[0].code==10);
    auto result=[&](){return io(kScanResult,&row,sizeof row);};
    nw_bss_info old=current;old.age_ms=60001;
    seen={old,current,neighbor};assert(!result() && row.ch.channel==157);
    assert(!result() && row.ch.channel==1 && row.timestamp==(stamp-10)*1000000);
    assert(result()==EIO && !cache_reader(stamp) && hesUi.expired.get()==1);
    events.clear();
    seen.clear();
    assert(!survey(3) && !started && deadlineMs==stamp+1500);
    stamp=deadlineMs;dispatch();assert(events.size()==1);
    events.clear();
    stamp+=15000;hes_panel_dark=1;
    assert(!survey(0) && !started && deadlineMs==stamp+1500);
    hes_panel_dark=0;seen={current,old};
    assert(!survey(3) && started==1 && radioFreqs==38 && deadlineMs==stamp+21000);
    const unsigned first=gScanning;
    stamp+=1500;dispatch();assert(events.empty() && gScanning==first);
    assert(!survey(0) && started==1 && gScanning==first);
    on_scan_done(1);on_scan_cache_updated();on_scan_cache_updated();on_scan_done(1);
    assert(!gScanning && events.size()==2 && events[0].code==10 && events[1].code==15);
    events.clear();
    assert(!survey(0) && deadlineMs==stamp+1500 && started==1);
    stamp=deadlineMs;dispatch();assert(events.size()==1);
    events.clear();
    stamp+=20000;radioError=1;assert(survey(0)==ENETDOWN && !gScanning);
    radioError=0;tearingUp=true;assert(survey(0)==EBUSY);tearingUp=false;
    assert(!survey(0) && started==3 && gScanning && deadlineMs==stamp+21000);
    stamp=deadlineMs;dispatch();on_scan_done(1);
    assert(!gScanning && events.size()==1 && hesUi.timeouts.get()==1);
    events.clear();
    syncDone=true;assert(!survey(0) && !gScanning && events.size()==1);
    events.clear();syncDone=false;
    seen.clear();assert(!survey(0));const unsigned merged=gScanning;
    assert(!survey(0) && merged==gScanning && (merged&3)==scanAir);
    radioError=1;assert(survey(0)==ENETDOWN && gScanning==merged);radioError=0;
    on_scan_done(1);assert(events.size()==1 && !gScanning);events.clear();
    seen={neighbor};
    assert(!survey(3) && gScanning);
    const auto cachedTicket=gScanning;
    assert(!io(kScanCacheClear,nullptr,0,0,&id) && gScanning==cachedTicket);
    assert(!io(kAbortScan,nullptr,0,0,&id) && !gScanning);
    assert(!io(kAbortScan,nullptr,0,0,&id) && events.size()==1 && events[0].code==10);
    events.clear();
    stamp+=50;dispatch();assert(events.empty());
    assert(!survey(3));
    uint32_t power[6]={1,1,0};
    assert(!io(kPower,nullptr,0,sizeof power,power));
    assert(!gPower && !carrier && !gScanning && scalar(kConnectionId)==0 &&
           scalar(kState)==0 && live()==ENOENT && result()==ENETDOWN && survey(0)==ENETDOWN);
    assert(events[0].code==4 && word(0,0)==1 && events[2].code==3 && word(2,24)==2);
    events.clear();stamp+=21000;dispatch();on_scan_done(1);on_connect_done(NW_RES_OK);
    assert(events.empty() && !carrier && !locked);
    power[2]=1;
    assert(!io(kPower,nullptr,0,sizeof power,power) && gPower && scalar(kState)==0);
    events.clear();station.state=NW_STA_AUTH;
    assert(!survey(0) && deadlineMs==stamp+1500);
    station.state=NW_STA_IDLE;on_connect_done(NW_RES_OK);
    assert(!carrier && events.empty());stamp=deadlineMs;dispatch();
    station.state=NW_STA_UP;gJoinPending=true;on_connect_done(NW_RES_OK);
    assert(scalar(kConnectionId)==2 && carrier);
    station.state=NW_STA_IDLE;on_link_lost(7);
    assert(!carrier && !gLinkUpMs && scalar(kConnectionId)==0);
    assert(hesUi.completed.get()==3 && hesUi.results.get()==2 && hesUi.ends.get()==1);
    // SW27k6 returned 17 cached BSSs but received no follow-up survey.
    // Reproduce that exact transaction and then deliver a changed radio list.
    events.clear();station.state=NW_STA_IDLE;stamp+=21000;
    seen.assign(17,neighbor);
    for(unsigned i=0;i<seen.size();i++)seen[i].bssid[5]=uint8_t(10+i);
    const unsigned before=started;
    iceland_wifi_menu_uc_opened();
    assert(!survey(3));events.clear();
    refresh_idle_scan(station);assert(started==before);
    stamp=deadlineMs;dispatch();assert(events.size()==1 && events[0].code==10);
    refresh_idle_scan(station);assert(started==before);
    stamp+=2999;refresh_idle_scan(station);assert(started==before);
    for(unsigned i=0;i<17;i++){
        assert(!result() && row.bssid[5]==10+i);
        if(i==0)stamp+=10; // active reader survives the first-result grace
        refresh_idle_scan(station);assert(started==before);
    }
    assert(result()==EIO);hesJoinRunning=true;
    refresh_idle_scan(station);assert(started==before);
    hesJoinRunning=false;refresh_idle_scan(station);
    assert(started==before+1 && radioFreqs==38 && hesUi.refreshed.get()==1);
    refresh_idle_scan(station);assert(started==before+1);
    seen={current};on_scan_done(1);on_scan_done(1);assert(events.size()==2);
    assert(!result() && row.ch.channel==157 && result()==EIO);
    iceland_wifi_menu_uc_opened();refresh_idle_scan(station);
    assert(started==before+1 && hesUi.refreshPending==1); // keep demand through cooldown
    stamp+=20000;
    for(unsigned reason=0;reason<6;++reason){
        iceland_wifi_menu_uc_opened();
        hes_panel_dark=reason==0;tearingUp=reason==1;gJoinPending=reason==2;
        station.state=reason==3?NW_STA_AUTH:reason==4?NW_STA_UP:reason==5?NW_STA_OFF:NW_STA_IDLE;
        refresh_idle_scan(station);assert(started==before+1);
    }
    station.state=NW_STA_IDLE;iceland_wifi_menu_uc_opened();
    reset_scan_policy();refresh_idle_scan(station);assert(started==before+1);
    iceland_wifi_menu_uc_opened();radioError=1;refresh_idle_scan(station);
    assert(started==before+2 && !gScanning && hesUi.refreshErrors.get()==1);
    radioError=0;iceland_wifi_menu_uc_opened();syncDone=true;refresh_idle_scan(station);
    assert(started==before+3 && !gScanning && hesUi.refreshed.get()==2);
    stamp+=21000;reset_scan_policy();hesUi.requests.value=0;
    iceland_wifi_menu_uc_opened();
    station.state=NW_STA_AUTH;refresh_idle_scan(station);assert(started==before+3);
    station.state=NW_STA_IDLE;refresh_idle_scan(station);assert(started==before+4);
    stamp+=21000;refresh_idle_scan(station);assert(started==before+4);
    seen={neighbor};assert(!survey(3));stamp=deadlineMs;dispatch();
    refresh_idle_scan(station);assert(started==before+4);
    stamp+=3000;refresh_idle_scan(station);assert(started==before+5);
    // New menu demand can consume a genuine background survey before
    // the 75-second auto-join window ends, with no competing scan.
    events.clear();reset_scan_policy();hesJoinRunning=true;
    on_scan_done(1);refresh_idle_scan(station);assert(events.empty());
    iceland_wifi_menu_uc_opened();seen={old};on_scan_done(1);
    refresh_idle_scan(station);assert(events.empty());
    seen={neighbor};on_scan_done(1);iceland_wifi_menu_uc_opened();
    assert(!result());assert(events.size()==1 && events[0].code==55);
    events.clear();refresh_idle_scan(station);assert(events.empty());
    assert(result()==EIO);refresh_idle_scan(station);
    assert(events.size()==1 && events[0].code==10 && hesUi.shared.get()==1);
    on_scan_done(1);refresh_idle_scan(station);
    assert(events.size()==1 && started==before+5);
    iceland_wifi_menu_uc_opened();on_scan_done(1);reset_scan_policy();
    refresh_idle_scan(station);assert(events.size()==1);
    hesJoinRunning=false;
    // Reproduce a boot association followed by a late client that asks
    // only for the cached list. Preserve the active BSS and DHCP window.
    stamp+=21000;syncDone=false;events.clear();
    station.state=NW_STA_UP;seen={current,neighbor};gJoinPending=true;
    on_connect_done(NW_RES_OK);
    const auto linkedAt=gLinkUpMs;
    const unsigned linkedBefore=started,conn=hesUi.id();
    events.clear();iceland_wifi_menu_uc_opened();assert(!live());
    refresh_link_events();refresh_link_events();
    assert(carrier && events.size()==4 && events[0].code==55 && events[1].code==2 &&
           events[2].code==3 && word(2,24)==3 && events[3].code==4 && !word(3,0));
    assert(hesUi.id()==conn && gLinkUpMs==linkedAt);
    events.clear();assert(!survey(3));stamp=deadlineMs;dispatch();
    assert(events.size()==1 && events[0].code==10);
    assert(!result() && !result() && result()==EIO);
    stamp=linkedAt+14999;refresh_idle_scan(station);assert(started==linkedBefore);
    ++stamp;tearingUp=true;refresh_idle_scan(station);assert(started==linkedBefore);
    tearingUp=false;refresh_idle_scan(station);assert(started==linkedBefore+1);
    assert(carrier && radioFreqs==38 && hesUi.linkedScans.get()==1 && !live());
    seen={current,neighbor,neighbor};seen[2].bssid[5]=11;on_scan_done(1);
    assert(events.size()==2 && events[1].code==10);
    assert(!result() && !result() && !result() && row.bssid[5]==11 && result()==EIO);
    events.clear();iceland_wifi_menu_uc_opened();assert(!live());refresh_link_events();
    assert(events.size()==1 && hesUi.replayed.get()==1);
    stamp+=19000;refresh_idle_scan(station);assert(started==linkedBefore+1);
    hes_panel_dark=1;stamp+=2000;refresh_idle_scan(station);hes_panel_dark=0;
    refresh_idle_scan(station);assert(started==linkedBefore+1 && !hesUi.refreshPending);
    on_link_lost(7);events.clear();refresh_link_events();
    assert(!carrier && events.empty());
    station.state=NW_STA_IDLE;seen.clear();stamp+=25000;syncDone=false;
    const unsigned counted=hesUi.completed.get();
    assert(!survey(0) && (gScanning&3u)==scanAir);
    on_scan_done(0);on_scan_cache_updated();
    assert(events.size()==1 && events[0].code==10 && !gScanning && resetAir);
    assert(hesUi.completed.get()==counted);
    assert(!survey(0) && (gScanning&3u)==scanAir);
    on_scan_done(1);reset_scan_policy();on_scan_cache_updated();
    assert(events.size()==2 && events[1].code==10);
    printf("HES en0 cache-only 17 BSSs, idle resurvey and fresh list, cancellation and power guards OK\n");
    // Concurrent CoreWLAN and menu readers keep distinct cursors. Exercise
    // both entry points, malformed rows, expiry and a cancelled generation.
    auto bad=current;bad.bssid[0]=1;
    auto hidden=current;hidden.ssid_len=0;hidden.bssid[5]=4;
    seen={bad,current,old,neighbor,hidden};
    const auto radios=started;
    assert(!result() && row.ch.channel==157);
    nw_bss_info bb{};
    assert(!next_bss(false,bb) && bb.freq_mhz==5785);
    readerPid=202;
    assert(!result() && row.ch.channel==157);
    assert(!result() && row.ch.channel==1);
    assert(!result() && !row.ssid_length && row.bssid[5]==4);
    assert(result()==EIO && cache_reader(stamp));
    readerPid=101;
    assert(!result() && row.ch.channel==1);
    assert(!next_bss(false,bb) && bb.freq_mhz==2412);
    survey_restart(true);
    assert(!next_bss(false,bb) && bb.bssid[5]==4);
    assert(!result() && row.ch.channel==157);
    stamp+=3001;
    assert(!cache_reader(stamp) && !result() && row.ch.channel==157);
    reset_scan_policy();
    for(readerPid=1;readerPid<=16;++readerPid)assert(!result() && row.ch.channel==157);
    assert(next_bss(true,bb)==EBUSY);
    stamp+=3001;
    assert(!next_bss(true,bb) && bb.freq_mhz==5785 && started==radios);
    printf("HES independent Apple80211 consumers, shared radio, invalid rows, hidden SSIDs and expiry OK\n");
    for(unsigned i=0;i<15;++i)hesUi.snapshot(i);
    printf("HES en0 Apple80211 live status, ABI, cache, scan merging, timeout, power and teardown OK\n");
}
