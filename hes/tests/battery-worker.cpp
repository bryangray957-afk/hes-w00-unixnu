// Replay the generated macOS worker. No kernel, timer, PMIC, or power actions.
#include <cassert>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#define HES_HONOR_QBG 1
#define HES_TYPEC 1
#include "../dp/HesAltMode.h"
static uint64_t hesPortState,hesPortFlags;
using event_t=void *;
static unsigned wakes,armed,blocks,cancels,waitCase;
enum {THREAD_UNINT=1,THREAD_WAITING,THREAD_AWAKENED,THREAD_CONTINUE_NULL};
static void thread_wakeup(event_t e){assert(e==&hesPortState);++wakes;}
static int assert_wait(event_t e,int how){
    assert(e==&hesPortState && how==THREAD_UNINT);
    ++armed;
    if(waitCase==1)hesPortState=75;
    return waitCase==2?THREAD_AWAKENED:THREAD_WAITING;
}
static int current_thread(){return 9;}
static void clear_wait(int t,int how){assert(t==9 && how==THREAD_AWAKENED);++cancels;}
static void thread_block(int resume){assert(resume==THREAD_CONTINUE_NULL);++blocks;}
#include "HesBattery.h"
#include "HesSoccpGrant.h"
using namespace hes::battery;
using Key=std::string;
using Dict=std::map<Key,unsigned>;
static uint64_t now;
static unsigned hes_panel_dark;
static uint64_t nowMs(){return now;}
static void IOSleep(unsigned ms){now+=ms;assert(now<400000);}
enum class Flow { Reject, Early, Late, Missing, WrongRole, Timeout, Reset, Dock, LateHello, Partial, Stamp, NoStampAck, BadStamp };
static Flow flow;
static bool realGauge(){return flow==Flow::Early || flow==Flow::LateHello || flow==Flow::Partial || flow==Flow::Late || flow==Flow::Stamp || flow==Flow::BadStamp;}
static unsigned stamps;
static unsigned hes_rtc_status(){return flow>=Flow::Stamp?1:5;}
static uint64_t hes_rtc_gauge_utc(){return hes_rtc_status()==1?1800000022ull:0ull;}
static unsigned reports;
static void hes_record(const char *msg){
    if(strncmp(msg,"MARK DAILY POWER ",17))return;
    unsigned ms,flags,mv;
    int pct,rm,current,uv,ua;
    assert(strlen(msg)<96 && sscanf(msg+17,"%u %u %d %d %u %d %d %d",
        &ms,&flags,&pct,&rm,&mv,&current,&uv,&ua)==8);
    assert(ms==now && current==-468);
    if(flags&8)assert(pct==-1 && rm==-1);
    if(flags&4){
        if(realGauge())assert(pct==100 && rm==9443 && (flags&64));
        else assert(pct==50 && rm==4995);
    }
    if(flags&2)assert(uv==4727000 && ua==541000);
    else assert(uv==-1 && ua==-1);
    ++reports;
}
#define XNU_TARGET_OS_OSX 1
#define OSDeclareDefaultStructors(x)
#define OSSafeReleaseNULL(x) do{if(x)(x)->release();x=nullptr;}while(0)
#define OSTypeAlloc(t) (&service<t>())
template<class T>static T &service(){static T t;return t;}
struct OSSymbol{
    Key key;
    static const OSSymbol *withCString(const char *s){return new OSSymbol{s};}
    void release()const{delete this;}
};
struct OSNumber {
    unsigned v;
    static OSNumber *withNumber(unsigned long long v,unsigned bits){assert(bits==32);return new OSNumber{unsigned(v)};}
    void release(){delete this;}
};
static OSNumber yes{1},no{0},*kOSBooleanTrue=&yes,*kOSBooleanFalse=&no;
struct OSDictionary {
    Dict data,sub;
    static OSDictionary *withCapacity(unsigned){return new OSDictionary;}
    void setObject(const char *k,OSNumber *v){data[k]=v->v;}
    bool getObject(const OSSymbol *k){return data.count(k->key);}
    void removeObject(const OSSymbol *k){data.erase(k->key);}
    void release(){delete this;}
};
using UInt32=unsigned;
constexpr unsigned kIOPMSetACAdaptorConnected=2,kIOPMSetValue=4,kIOReturnSuccess=0;
static std::vector<unsigned> events;
static unsigned mv;
static bool haveSample;
struct IOService{
    static IOService *getPlatform(){return &service<IOService>();}
    static IOService *getPMRootDomain(){return getPlatform();}
    void setProperty(const char *k,unsigned v,unsigned bits){
        assert(Key(k)=="HESBatteryMillivolts" && bits==32 && v==4403);mv=v;
    }
    void setProperty(const char *k,const char *v){
        assert(Key(k)=="HESPowerSample" && *v && strlen(v)<79);haveSample=true;
    }
    void removeProperty(const char *k){
        if(Key(k)=="HESPowerSample"){haveSample=false;return;}
        assert(Key(k)=="HESBatteryMillivolts");mv=0;
    }
    unsigned receivePowerNotification(unsigned e){events.push_back(e);return 0;}
};
static unsigned registrations,updates;
static Dict visible;
struct IOPMPowerSource {
    bool init(){return true;}
    bool attach(IOService *s){return !!s;}
    void release(){assert(false);}
    OSDictionary cache,*properties=&cache;
    bool settingsChangedSinceUpdate=false;
    OSSymbol capable{"Capable"},voltage{"Voltage"},cycles{"CycleCount"};
    const OSSymbol *externalChargeCapableKey=&capable,*voltageKey=&voltage,*cycleCountKey=&cycles;
    void removeProperty(const OSSymbol *k){visible.erase(k->key);}
    void setPSProperty(const OSSymbol *k,OSNumber *v){cache.data[k->key]=v->v;}
    void setPSProperty(const OSSymbol *k,OSDictionary *d){cache.sub=d->data;cache.data[k->key]=1;}
    void updateStatus(){
        for(const auto &p:cache.data)visible[p.first]=p.second;
        ++updates;
        assert(cache.data==visible);
        assert(visible.at("BatteryInstalled")==1 && visible.at("MaxCapacity")==100);
    }
    void registerService(){assert(updates==1 && visible.at("CurrentCapacity")==unsigned(realGauge()?100:50));++registrations;}
#define STUB(method,key) void set##method(unsigned v){cache.data[key]=v;}
    STUB(BatteryInstalled,"BatteryInstalled") STUB(ExternalConnected,"Connected")
    STUB(ExternalChargeCapable,"Capable") STUB(IsCharging,"Charging")
    STUB(CurrentCapacity,"CurrentCapacity") STUB(MaxCapacity,"MaxCapacity")
    STUB(TimeRemaining,"TimeRemaining") STUB(AtWarnLevel,"Warning")
    STUB(AtCriticalLevel,"Critical") STUB(Voltage,"Voltage") STUB(CycleCount,"CycleCount")
#undef STUB
};
struct Win {uint8_t *va;};
struct QcomSmem{};struct QcomSmemPartition{};
struct QcomGlinkChannel {uint8_t up,intent_asked;};
struct QcomGlink {struct {bool data;} rx;bool broken;};
constexpr unsigned QcomGlinkOk=0,QcomGlinkCorrupt=1,kItemRx=0,QcomSmemOk=0;
constexpr int QcomGlinkAgain=-1;
static unsigned qcom_smem_find(...){assert(false);return 1;}
static void qcom_glink_set_rx(...){assert(false);}
static unsigned qcom_glink_poll(QcomGlink *);
static int qcom_glink_send(QcomGlink *,QcomGlinkChannel *,const void *,unsigned);
#include "battery-monitor.inc"

static BattWorkerCtx c{};
static unsigned scans,hello,expected,diagnostics;
static uint64_t previous,swapped;
static bool reopened;
static unsigned blockedSends,acceptedSends,models,profiles,profileAttempts;
static void detect(unsigned role=0){
    uint32_t e[132]={gaugeOwner,1,0x10002,0x104,role};
    onSoccpRx(&c,nullptr,reinterpret_cast<uint8_t *>(e),sizeof e);
}
static int qcom_glink_send(QcomGlink *,QcomGlinkChannel *,const void *data,unsigned n){
    if(n==sizeof(LinkUp)){
        const LinkUp presence{};
        assert(!memcmp(data,&presence,n) && now>=c.opened+250 && !c.announced);
        ++hello;
        if(flow==Flow::LateHello){
            assert(hello<14);
            if(now-c.opened<3200)return QcomGlinkAgain;
            assert(scans && diagnostics && !acceptedSends);
        }
        return 0;
    }
    if(n==sizeof(hesQbgProfile)){
        assert(realGauge() && acceptedSends==1 && models==1 && !profiles &&
               c.announced && !c.waiting && !registrations && !memcmp(data,hesQbgProfile,n));
        if(!profileAttempts++)return QcomGlinkAgain;
        ++profiles;
        return QcomGlinkOk;
    }
    if(n==sizeof(QbgRegister)){
        if(c.startup.stage==GaugeStartup::Clock){
            assert(acceptedSends==1 && !stamps && !models && !profiles && c.announced && !c.waiting);
            uint32_t expected[133]={gaugeOwner,1,0x10001,0x32,1800000022u};
            expected[132]=8;
            assert(hes_rtc_status()==1 && !memcmp(data,expected,sizeof expected));
            ++stamps;
            return QcomGlinkOk;
        }
        if(c.startup.stage==GaugeStartup::Model){
            assert(acceptedSends==1 && !models && !profiles && c.announced &&
                   !c.waiting && !memcmp(data,hesBatteryModel,n));
            ++models;
            return QcomGlinkOk;
        }
        const QbgRegister reg{};
        assert(!memcmp(data,&reg,n) && c.announced && !c.waiting && !acceptedSends);
        if(blockedSends<2){++blockedSends;return QcomGlinkAgain;}
        ++acceptedSends;
        return QcomGlinkOk;
    }
    Packet p{};
    assert((c.announced || flow==Flow::LateHello) && !c.waiting && query(c.cursor,p)==n && !memcmp(data,&p,n));
    if(c.cursor==0){
        assert(!scans || expected>=FgState || reopened ||
               (flow==Flow::Dock && scans==2 && expected==UsbVoltage+1));
        ++scans;
        if(flow==Flow::Dock && scans>1){
            if(scans==2)assert(now-previous<2000 && visible.at("HESReadingStale"));
            if(scans==3)assert(!haveSample && swapped && now-swapped>=340 && now-swapped<750);
            if(scans==4)assert(now-previous<850 && (events==std::vector<unsigned>{6}));
        }
        if(flow!=Flow::Reject){
            if(!registrations)assert(!updates);
            previous=now;expected=0;
        }else if(scans>1 && scans<=7){
            const unsigned gap=scans<=4?3000:scans==5?10000:30000;
            assert(now-previous>=gap && now-previous<gap+1000);
            assert(!registrations && !updates && events.empty() && mv);
        }
        if(scans==5 && flow==Flow::Reject)hes_panel_dark=1;
        if(scans==8)assert(visible.at("Capable")==1 && visible.at("Charging")==1);
        if(scans==9)assert(!visible.count("Capable") && !visible.count("CycleCount") &&
                           !visible.count("Temperature") && !visible.count("Voltage") &&
                           !service<AppleSmartBattery>().cache.sub.count("Voltage"));
        if(scans==10)assert(visible.at("Capable")==0 && !visible.at("Connected") && updates==3);
        if(scans==12)assert(updates==3);
        if(scans==13)assert(updates==4);
        previous=now;expected=0;
    }
    assert(c.cursor==expected++);
    if(c.cursor==FgState)++diagnostics;
    return 0;
}
static unsigned qcom_glink_poll(QcomGlink *){
    if(!c.up){
        ++now;onSoccpState(&c,nullptr,1);return 0;
    }
    c.port.due=UINT64_MAX;
    c.alt.subscribed=true; // other tests cover UCSI wire and HPD
    if(flow==Flow::Dock){
        if(scans==1 && !c.waiting && !c.port.state()){
            assert(haveSample && registrations && visible.at("Charging"));
            c.port.publish(hesusb::Role::Host);
            c.port.raw=0xb0000u;
            // A different data role doesn't imply the end of charging.
        }
        if(scans==2 && c.waiting && c.cursor==UsbVoltage){
            if(!swapped){
                swapped=now;
                c.port.raw^=1u<<20; // PD power swap only
                return 0;
            }
            if(now-swapped<340)return 0;
        }
    }
    if(scans==(flow==Flow::Reject?14:4) && !c.waiting)return QcomGlinkCorrupt;
    if(c.startup.pending && flow!=Flow::Reject){
        if(c.startup.stage==GaugeStartup::Base){
            if(flow==Flow::Timeout)return 0;
            if(flow==Flow::Reset){onSoccpState(&c,nullptr,0);return 0;}
            if(flow==Flow::Early || flow==Flow::LateHello || flow==Flow::Partial || flow>=Flow::Stamp){detect();detect();}
            if(flow==Flow::WrongRole)detect(1);
        }
        const bool stamp=c.startup.stage==GaugeStartup::Clock;
        if(stamp && flow==Flow::NoStampAck)return 0;
        const unsigned op=c.startup.stage==GaugeStartup::Profile?0x10003u:0x10001u;
        uint32_t ack[]={gaugeOwner,1,op^2u,0};
        onSoccpRx(&c,nullptr,reinterpret_cast<uint8_t *>(ack),sizeof ack);
        assert(c.startup.pending);
        ack[2]=op;
        if(stamp && flow==Flow::BadStamp)ack[3]=1;
        onSoccpRx(&c,nullptr,reinterpret_cast<uint8_t *>(ack),sizeof ack-1);
        assert(c.startup.pending);
        onSoccpRx(&c,nullptr,reinterpret_cast<uint8_t *>(ack),sizeof ack);
        assert(!c.startup.pending && c.startup.result==(ack[3]?-2:1) && !registrations);
        return 0;
    }
    if(c.startup.pending){
        const uint32_t rejected[]={gaugeOwner,1,0x10001,1};
        onSoccpRx(&c,nullptr,reinterpret_cast<const uint8_t *>(rejected),sizeof rejected);
        assert(!c.startup.pending && c.startup.result==-2);
        return 0;
    }
    if(!c.waiting)return 0;
    if(scans==13 && !reopened){
        onSoccpState(&c,nullptr,0);
        ++now;onSoccpState(&c,nullptr,1);reopened=true;return 0;
    }
    const unsigned f=c.cursor;
    if(flow==Flow::Late && scans==2 && f==Capacity){
        detect();assert(c.waiting);
    }
    if(scans==1 && f==Present)now+=500; // reply at deadline, Capacity must follow
    if(f<Fields){
        const bool fallback=(flow==Flow::Reject && scans>6) || flow==Flow::Dock;
        const bool changed=fallback || (models && scans>1);
        const int32_t values[]={scans<8?1:scans==8?3:2,1,5000,scans<9,4403000,250,9,
                                fallback?4994500:2083300,changed?10000000:4000000,changed?9989000:4000000,
                                -468,4727000,541000,scans<9};
        Packet p{32778,1,reads[f].op,reads[f].id,uint32_t(values[f]),
                 unsigned(scans==8 && (f==Temp || f==Cycles || f==Voltage))};
        if(flow==Flow::Partial && scans==1 && f==Voltage)p.c=1;
        if(flow==Flow::Dock && scans>=3){
            if(f==Usb || f==UsbEnd)p.b=0;
            if(f==Status)p.b=2;
            if(f==UsbEnd && scans==3)p.c=1;
        }
        onSoccpRx(&c,nullptr,reinterpret_cast<uint8_t *>(&p),sizeof p);
    }else{
        uint32_t w[133]={gaugeOwner,1,gaugeGet,f==Gauge?gaugeID:f==FgState?stateID:ccID,1,5000};
        if(f==FgState)w[4]=0;
        w[9]=4000;w[12]=2000;w[14]=425496;w[15]=4000;w[132]=f==Gauge?48:4;
        if(f==Gauge && ((flow==Flow::Reject && scans>6) || flow==Flow::Dock))w[132]=0;
        if(f==Gauge && profiles && scans>=3){w[5]=10000;w[9]=9989;w[12]=9443;}
        onSoccpRx(&c,nullptr,reinterpret_cast<uint8_t *>(w),sizeof w);
    }
    assert(!c.waiting);
    return 0;
}
int main(int argc,char **argv){
    if(argc==2){
        if(!strcmp(argv[1],"early"))flow=Flow::Early;
        else if(!strcmp(argv[1],"late"))flow=Flow::Late;
        else if(!strcmp(argv[1],"late-hello"))flow=Flow::LateHello;
        else if(!strcmp(argv[1],"partial"))flow=Flow::Partial;
        else if(!strcmp(argv[1],"missing"))flow=Flow::Missing;
        else if(!strcmp(argv[1],"wrongrole"))flow=Flow::WrongRole;
        else if(!strcmp(argv[1],"timeout"))flow=Flow::Timeout;
        else if(!strcmp(argv[1],"reset"))flow=Flow::Reset;
        else if(!strcmp(argv[1],"dock"))flow=Flow::Dock;
        else if(!strcmp(argv[1],"stamp"))flow=Flow::Stamp;
        else if(!strcmp(argv[1],"stamp-timeout"))flow=Flow::NoStampAck;
        else if(!strcmp(argv[1],"stamp-reject"))flow=Flow::BadStamp;
        else assert(false);
    }
    hesPortState=66;
    hes_typec_wait(75);assert(!armed);
    waitCase=1;hes_typec_wait(66);assert(armed==1 && cancels==1 && !blocks);
    waitCase=2;hes_typec_wait(75);assert(armed==2 && cancels==1 && !blocks);
    waitCase=0;hes_typec_wait(75);assert(armed==3 && cancels==1 && blocks==1);
    hesPortState=0;
    QcomGlinkChannel session{1,0};
    c.ch=&session;
    c.glink.rx.data=true;
    monitor(&c);
    assert(stamps==unsigned(flow>=Flow::Stamp));
    if(flow==Flow::Stamp)assert(c.startup.clockResult==1);
    if(flow==Flow::BadStamp)assert(c.startup.clockResult==-2);
    if(flow==Flow::NoStampAck)assert(c.startup.clockResult==-3 && !models && !profiles);
    if(flow==Flow::Dock){
        assert(wakes);
        assert(reports==3 && scans==4 && !acceptedSends && !profiles && registrations==1);
        assert(!visible.at("Charging") && !visible.at("Connected") && (events==std::vector<unsigned>{6,2}));
        puts("HES live dock role, PD swap, delayed GET and failed final ONLINE OK");
        return 0;
    }
    if(flow!=Flow::Reject){
        assert(scans==4 && acceptedSends==1);
        if(flow==Flow::LateHello || flow==Flow::Partial){
            assert(diagnostics>=2 && now<30000 && registrations==1);
            assert(flow==Flow::LateHello?hello>=4:hello==1);
        }
        assert(models==unsigned(realGauge() || flow==Flow::Missing));
        assert(profiles==unsigned(realGauge()) && registrations==unsigned(realGauge()));
        if(realGauge()){
            assert(visible.at("HESHonorGauge")==1 && visible.at("AppleRawCurrentCapacity")==9443);
            assert(c.startup.profileResult==1 && profileAttempts==2 && c.startup.modelResult==1);
        }else assert(!updates && !profiles);
        if(flow==Flow::Timeout)assert(c.startup.lastResult==-3);
        if(flow==Flow::Reset)assert(c.startup.lastResult==-4);
        puts(argv[1]);return 0;
    }
    assert(hello==2 && scans==14 && diagnostics==2 && !mv && reports==13 && !haveSample);
    assert(blockedSends==2 && acceptedSends==1 && c.startup.lastResult==-2);
    assert(registrations==1 && updates==6 && visible.at("HESReadingStale"));
    assert((events==std::vector<unsigned>{6,2}));
    puts("HES QBG, late replies, reconnect, idle backoff, PM matching and lost properties OK");
}
