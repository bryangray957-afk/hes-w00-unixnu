// The actual boot-association worker with a simulated clock and radio.
// No saved credentials or network operations are used.
#include <cassert>
#include <initializer_list>
#include <cstdio>
#include "../daily/HesJoin.h"
#include "../daily/HesPanel.h"
#include "nw_abi.h"
extern "C" {
#include "nw_control_endpoint.h"
}
using wait_result_t=int;
enum Scenario {Cold,Delayed,Busy,NoSession,OnlyOpen,NoBSS,Other,Off,Manual,DuringScan,
               Rejected,Unsupported,TimedOut,Missing,Truncated,Invalid,AlreadyUp};
static Scenario scenario;
static hes::Network fixture;
static unsigned seconds,attempts,scans,finished,closed;
static unsigned hes_join_state;
static bool joinLocked,gPower=true,*gLock=&joinLocked,injectManual;
struct ScanGuard {
    ScanGuard(){assert(!joinLocked);joinLocked=true;if(injectManual)takeover();}
    ~ScanGuard(){assert(joinLocked);joinLocked=false;}
    void takeover();
};
static bool gUserJoin,gKeyed,gAssocModern,gJoinPending,gLinkSuppressed,hesJoinArmed,hesJoinRunning;
void ScanGuard::takeover(){gUserJoin=true;}
enum {kAssocPending=0,kAssocFailed=2};
static int gAssocResult;
static void *current_thread(){return &finished;}
static void thread_terminate(void *t){assert(t==&finished);++finished;}
static void IOSleep(unsigned ms){
    assert(ms==1000 && !joinLocked);++seconds;
    if(scenario==Manual && seconds==1)gUserJoin=true;
}
static void sheng_wifi_wake(){}
static int sheng_fw_open(const char *s,void **p,uint64_t *n){
    assert(!strcmp(s,"/private/var/firmware/kiwi/hes-join.bin"));
    if(scenario==Missing)return 1;
    *p=&fixture;*n=sizeof fixture-(scenario==Truncated);
    return 0;
}
static void sheng_fw_close(void *h){assert(h==&fixture);++closed;}
static int sheng_fw_read(void *h,uint64_t at,void *p,size_t n){
    assert(at==0 && n==sizeof fixture);memcpy(p,h,n);
    if(scenario==Invalid)static_cast<unsigned char *>(p)[37]=0;
    return 0;
}
void nw_wifi_control_stats_get(struct nw_control_stats *s){
    s->active_session=scenario!=NoSession && (scenario!=Delayed || seconds>=104);
}
static int simulatedState=-1;
void nw_wifi_status_get(struct nw_wifi_status *s){
    if(simulatedState>=0){s->state=simulatedState;return;}
    s->state=NW_STA_IDLE;
    if(scenario==Off)s->state=NW_STA_OFF;
    if(scenario==AlreadyUp)s->state=NW_STA_UP;
    if(scenario==Busy && seconds<18)s->state=NW_STA_SCANNING;
    if(!attempts)return;
    if(scenario==Rejected)s->result=NW_RES_BAD_KEY;
    else if(scenario==Unsupported)s->result=NW_RES_UNSUPPORTED;
    else if(scenario==TimedOut)s->result=NW_RES_TIMEOUT;
    else s->state=NW_STA_UP;
}
int nw_wifi_scan(const uint8_t *s,size_t n){assert(joinLocked && !s && !n);++scans;return 0;}
int nw_wifi_bss_count(){return !scans || scenario==NoBSS?0:3;}
int nw_wifi_bss_get(int i,struct nw_bss_info *b){
    if(scenario==DuringScan)gUserJoin=true;
    b->ssid_len=fixture.length;
    memcpy(b->ssid,fixture.ssid,sizeof b->ssid);
    b->bssid[5]=(uint8_t)(i+1);
    b->signal_dbm=i==0?-30:i==1?-73:-48;
    b->caps=i && scenario!=OnlyOpen?16:0;
    if(scenario==Other)b->ssid_len--;
    return 0;
}
int nw_wifi_connect(const uint8_t *s,size_t n,const uint8_t *b,const char *p,size_t len){
    assert(s && n==fixture.length && !memcmp(s,fixture.ssid,n) && b && b[5]==3);
    assert(p && len==64 && !memcmp(p,fixture.key,64));
    assert(joinLocked && !gUserJoin && gKeyed && gJoinPending && !gLinkSuppressed && gAssocModern && gAssocResult==kAssocPending);
    ++attempts;return 0;
}
#include "../daily/HesJoin.inc"
// Replay the actual generated kPower handler with a fake Apple80211 client.
namespace power {
bool gPower=true,hesPaused=false;
hes::BootLink hesBootLink{};
unsigned writes,leaves,events,notes,available,wakes;
constexpr int kEvPowerChanged=1;
void nw_wifi_power(bool on){assert(on==gPower);++writes;}
void disconnect_user(){gUserJoin=true;++leaves;}
void hesJoinEvent(unsigned kind,int detail){
    assert(kind==1 && (detail!=gPower || (detail && simulatedState==NW_STA_OFF)));
    ++notes;
}
void post_event(int kind,void *p,int size){assert(kind==kEvPowerChanged && !p && !size);++events;}
void post_driver_available(bool on){assert(on==gPower);++available;}
void sheng_wifi_wake(){++wakes;}
void log(int,const char *,...){}
int toggle(bool on){
    const uint32_t in[]={1,1,on};
    const uint64_t nowMs=125000;
#include "wifi-power.inc"
    return 0;
}
void check(){
    gUserJoin=hesJoinRunning=false;
    hesJoinArmed=true;
    for(simulatedState=NW_STA_IDLE;simulatedState<=NW_STA_UP;simulatedState++)
        assert(toggle(true)==0 && !writes && !leaves && !gUserJoin);
    assert(!notes && events==NW_STA_UP);
    simulatedState=NW_STA_UP;
    assert(!toggle(false) && !gPower && gUserJoin && hesPaused);
    assert(!toggle(false) && writes==1 && leaves==1 && hesPaused);
    simulatedState=NW_STA_OFF;
    assert(!toggle(true) && !gUserJoin && !hesPaused && hesJoinArmed);
    assert(writes==2 && notes==2 && wakes==2 && available==2);
    hesJoinArmed=false;hesJoinRunning=true;
    assert(!toggle(false) && hesPaused && gUserJoin);
    assert(!toggle(true) && !hesPaused && !gUserJoin && hesJoinArmed);
    gUserJoin=true;hesJoinRunning=false;
    assert(!toggle(false) && !hesPaused && gUserJoin);
    assert(!toggle(true) && !hesPaused && gUserJoin);
    assert(writes==6 && leaves==3 && notes==6 && wakes==6 && available==6);
    assert(!toggle(true) && writes==7 && notes==7 && gUserJoin);
    // MqCR5H: the first leave happened ~909s after a successful boot
    // association. Until a real radio cycle, the leave is authoritative.
    hesBootLink.up(116204);
    assert(hesBootLink.keep(1024324,true));
    assert(!hesBootLink.keep(1024900,true));
    hesBootLink.cancel();
    gUserJoin=true;hesJoinArmed=false;simulatedState=NW_STA_IDLE;
    assert(!toggle(true) && gUserJoin && !hesJoinArmed);
    assert(!toggle(false) && hesPaused && gUserJoin);
    assert(!toggle(true) && !hesPaused && !gUserJoin && hesJoinArmed);
    hesBootLink.manual();gUserJoin=true;
    assert(!toggle(false) && !hesPaused);
    assert(!toggle(true) && gUserJoin && !hesBootLink.canRestore());
    simulatedState=-1;
}
}
static void check(Scenario input,unsigned count,unsigned state){
    scenario=input;
    seconds=attempts=scans=finished=closed=0;
    gUserJoin=gKeyed=gAssocModern=gJoinPending=false;
    hesJoinArmed=hesJoinRunning=false;
    gLinkSuppressed=true;
    hes_join_state=~0u;
    gAssocResult=kAssocFailed;
    autoJoin(nullptr,0);
    assert(finished==1 && closed==(input==Missing?0u:1u) && attempts==count && hes_join_state==state);
    assert(!hesJoinRunning && hesJoinArmed==(count && state==HesJoinIdle));
    if(input==Delayed)assert(seconds>=104);
    if(input==Busy)assert(seconds>=18);
    if(input==Off || input==NoSession || input==Manual || input==AlreadyUp)assert(!scans);
    assert(seconds<=180 && scans<=10);
}
int main(){
    memcpy(fixture.magic,"HES1",4);memcpy(fixture.ssid,"TEST",4);fixture.length=4;
    memset(fixture.key,'e',sizeof fixture.key);
    hes::Network nets[2]={fixture,fixture};
    nets[1].ssid[0]='B';
    unsigned available=3;
    for(bool read:{false,true}){
        hes::mergeSaved(nets,available,[&](uint8_t *p,unsigned n){memset(p,1,n);return read;});
        assert(available==3 && nets[1].valid() && nets[1].ssid[0]=='B');
    }
    hes::mergeSaved(nets,available,[](uint8_t *p,unsigned n){memcpy(p,&fixture,n);return true;});
    assert(available==3 && nets[0].ssid[0]=='B' && nets[1].ssid[0]=='T');
    injectManual=true;check(Cold,0,HesJoinIdle);injectManual=false;assert(!joinLocked);
    for(auto s:{Cold,Delayed,Busy})check(s,1,HesJoinIdle);
    for(auto s:{NoSession,OnlyOpen,NoBSS,Other,Off})check(s,0,HesJoinTimeout);
    for(auto s:{Manual,DuringScan,AlreadyUp})check(s,0,HesJoinIdle);
    for(auto s:{Rejected,Unsupported})check(s,1,HesJoinRejected);
    for(auto s:{Missing,Truncated,Invalid})check(s,0,HesJoinInvalid);
    check(TimedOut,3,HesJoinTimeout);
    hes::Recovery w{};
    for(unsigned i=0;i<120;i++){
        assert(!w.poll(false,false,true,false,false));
        assert(!w.poll(true,false,true,true,false));
        assert(!w.poll(true,false,true,false,true));
        assert(!w.poll(true,false,false,false,false));
    }
    for(unsigned cycle=0;cycle<3;cycle++){
        assert(!w.poll(true,true,false,false,false));
        for(unsigned i=1;i<(2u<<cycle);i++)assert(!w.poll(true,false,true,false,false));
        assert(w.poll(true,false,true,false,false));
    }
    for(unsigned i=0;i<120;i++)assert(!w.poll(true,false,true,false,false));
    for(unsigned i=0;i<60;i++)assert(!w.poll(true,true,false,false,false));
    assert(!w.poll(true,false,true,false,false));
    assert(!w.poll(true,false,true,true,false));
    assert(!w.poll(true,false,true,false,false));
    assert(w.poll(true,false,true,false,false));
    hesJoinRunning=true;autoJoin(nullptr,0);
    assert(finished==2 && closed==1 && hesJoinRunning);
    power::check();
    hes::BootLink first{};
    assert(!first.keep(100,true));
    first.up(1000);
    assert(!first.keep(1001,false) && first.keep(1001,true));
    assert(first.keep(1400,true) && !first.keep(1501,true));
    first.up(32000);assert(!first.keep(32001,true));
    hes::BootLink later{};
    later.up(11000);
    assert(later.keep(34000,true));
    later.cancel();later.up(34001);assert(!later.keep(34002,true));
    hes::BootLink late{};
    late.up(116204);
    assert(!late.keep(1024324,false) && late.keep(1024324,true));
    assert(late.keep(1024823,true) && !late.keep(1024824,true));
    late.manual();assert(!late.canRestore() && !late.keep(1024900,true));
    puts("HES Wi-Fi boot join, 17 scenarios + loss, backoff, manual override, single worker and repeated ON/OFF OK");
}
