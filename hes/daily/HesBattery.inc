// SPDX-License-Identifier: BSD-2-Clause-Patent
// SOCCP SMEM/IPCC and power-source helpers from IcelandBatteryProbe.cpp.
// @headers
#include "HesBattery.h"
#ifdef HES_TYPEC
#include "../dp/HesAltMode.h"
#include "HesSoccpGrant.h"
#include <kern/thread.h>
#include <kern/sched_prim.h>
extern "C" unsigned hes_rtc_status();
extern "C" uint64_t hes_rtc_gauge_utc();
static uint64_t hesPortState,hesPortFlags;
extern "C" unsigned hes_typec_flags(unsigned expected){
    const uint64_t value=__atomic_load_n(&hesPortFlags,__ATOMIC_ACQUIRE);
    return unsigned(value>>32)==expected?unsigned(value):0;
}
extern "C" unsigned hes_typec_state(){
    return unsigned(__atomic_load_n(&hesPortState,__ATOMIC_ACQUIRE));
}
// Only the parked role worker waits here, after controller teardown
// and release of the USB/UFS transition lock. Close the check/arm race.
extern "C" void hes_typec_wait(unsigned expected){
    if(hes_typec_state()!=expected)return;
    if(assert_wait(event_t(&hesPortState),THREAD_UNINT)!=THREAD_WAITING)return;
    if(hes_typec_state()!=expected)(void)clear_wait(current_thread(),THREAD_AWAKENED);
    else (void)thread_block(THREAD_CONTINUE_NULL);
}
extern "C" unsigned hes_dp_state(unsigned expected){
    const auto v=__atomic_load_n(&hesPortState,__ATOMIC_ACQUIRE);
    return unsigned(v)==expected?unsigned(v>>32):0;
}
#endif
#if defined(XNU_TARGET_OS_OSX) && XNU_TARGET_OS_OSX
#include <IOKit/pwr_mgt/IOPMPrivate.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#endif
#ifdef HES_FAST_CHARGE
extern "C" boolean_t PE_parse_boot_argn(const char *arg_string, void *arg_ptr, int max_arg);
#endif
extern "C" unsigned hes_panel_dark;
extern "C" void hes_record(const char *);
extern "C" void hes_battery_static_init() __asm__("__GLOBAL__sub_I_HesBattery.cpp");

class AppleSmartBattery : public IOPMPowerSource {
    OSDeclareDefaultStructors(AppleSmartBattery)
    bool published=false;
#if defined(XNU_TARGET_OS_OSX) && XNU_TARGET_OS_OSX
    int lastAC=-1;
#endif
    // updateStatus copies the cache, but doesn't delete disappeared keys.
    void forget(const OSSymbol *key){
        if(key && properties && properties->getObject(key)){
            properties->removeObject(key);
            removeProperty(key);
            settingsChangedSinceUpdate=true;
        }
    }
    void forgetNamed(const char *name){
        if(auto *key=OSSymbol::withCString(name)){forget(key);key->release();}
    }
// @properties
public:
    void publish(const hes::battery::Sample &s){
        using namespace hes::battery;
        const unsigned pct=s.percent();
        const bool ac=s.value[Usb];
        setBatteryInstalled(true);
        setExternalConnected(ac);
        if(s.capable()<0)forget(externalChargeCapableKey);
        else setExternalChargeCapable(s.capable()!=0);
        setFlag("AppleRawExternalConnected",ac);
        setIsCharging(s.charging());
        setFlag("FullyCharged",s.full());
        setCurrentCapacity(pct);
        setMaxCapacity(100);
        setTimeRemaining(0xffff);
        setAtWarnLevel(!ac && pct<=10);
        setAtCriticalLevel(!ac && pct<=2);
        if(s.millivolts())setVoltage(s.millivolts());
        else forget(voltageKey);
        if(s.has(Temp))setNum("Temperature",s.value[Temp]);
        else forgetNamed("Temperature");
        if(s.has(Cycles))setCycleCount(s.value[Cycles]);
        else forget(cycleCountKey);
        setNum("DesignCapacity",s.mah(Design));
        if(s.gaugeFull || s.has(Full)){
            setNum("AppleRawMaxCapacity",s.mah(Full));
            setNum("NominalChargeCapacity",s.mah(Full));
        }
        if(s.remainingMah()>=0)setNum("AppleRawCurrentCapacity",s.remainingMah());
        else forgetNamed("AppleRawCurrentCapacity");
        setFlag("HESHonorGauge",s.gaugeFull!=0);
        setNum("HESHonorSOC",s.gaugeFull?int(s.gaugeSoc):-1);
        setNum("HESBatteryManagerSOC",s.has(Capacity)?s.value[Capacity]:-1);
#ifdef HES_FAST_CHARGE
        if(s.has(Current)){
            setNum("Amperage",s.value[Current]/1000);
            setNum("InstantAmperage",s.value[Current]/1000);
            setNum("HESRawBatteryCurrent",s.value[Current]);
        }else{
            forgetNamed("Amperage");
            forgetNamed("InstantAmperage");
            forgetNamed("HESRawBatteryCurrent");
        }
        if(ac){
            const unsigned usbMv=s.has(UsbVoltage) && s.value[UsbVoltage]>0 ? unsigned(s.value[UsbVoltage])/1000u : 0u;
            const unsigned usbMa=s.has(UsbCurrent) && s.value[UsbCurrent]>0 ? unsigned(s.value[UsbCurrent])/1000u : 0u;
            const unsigned watts=hes::battery::adapterWatts(s);
            setNum("HESUsbVoltageMv",int64_t(usbMv));
            setNum("HESUsbCurrentMa",int64_t(usbMa));
            if(s.haveScState)setNum("HESDcScState",int64_t(s.scState));
            if(s.haveAdapterType)setNum("HESAdapterType",int64_t(s.adapterType));
            if(auto *ad=OSDictionary::withCapacity(6)){
                auto putA=[&](const char *key,unsigned val){
                    if(auto *n=OSNumber::withNumber((unsigned long long)val,32)){
                        ad->setObject(key,n);n->release();
                    }
                };
                if(usbMv){putA("Voltage",usbMv);putA("AdapterVoltage",usbMv);}
                if(usbMa)putA("Current",usbMa);
                putA("Watts",watts);
                ad->setObject("IsWireless",kOSBooleanFalse);
                if(auto *desc=OSString::withCString(watts>=20?"USB-PD/Honor Fast Charger":"USB Charger")){
                    ad->setObject("Description",desc);desc->release();
                }
                if(auto *k=OSSymbol::withCString("AdapterDetails")){setPSProperty(k,ad);k->release();}
                ad->release();
            }
        }else{
            forgetNamed("AdapterDetails");
            forgetNamed("HESUsbVoltageMv");
            forgetNamed("HESUsbCurrentMa");
            forgetNamed("HESDcScState");
            forgetNamed("HESAdapterType");
        }
#endif
        // Match the power-source dictionary used by the macOS consumer.
        if(auto *data=OSDictionary::withCapacity(7)){
            auto put=[&](const char *key,unsigned val){
                if(auto *n=OSNumber::withNumber((unsigned long long)val,32)){
                    data->setObject(key,n);n->release();
                }
            };
            put("StateOfCharge",pct);
            put("DesignCapacity",s.mah(Design));
            if(s.has(Cycles))put("CycleCount",s.value[Cycles]);
            if(s.has(Voltage))put("Voltage",s.value[Voltage]/1000);
            if(s.gaugeFull || s.has(Full)){
                put("AppleRawMaxCapacity",s.mah(Full));
                put("NominalChargeCapacity",s.mah(Full));
            }
            if(s.remainingMah()>=0)put("AppleRawCurrentCapacity",unsigned(s.remainingMah()));
            if(auto *k=OSSymbol::withCString("BatteryData")){setPSProperty(k,data);k->release();}
            data->release();
        }else forgetNamed("BatteryData");
        setFlag("HESReadingStale",false);
        updateStatus();
#if defined(XNU_TARGET_OS_OSX) && XNU_TARGET_OS_OSX
        // Only a complete HES sample is allowed to change the PM root state.
        if(lastAC!=int(ac)){
            auto *root=IOService::getPMRootDomain();
            UInt32 event=kIOPMSetACAdaptorConnected;
            if(ac)event|=kIOPMSetValue;
            if(root && root->receivePowerNotification(event)==kIOReturnSuccess)lastAC=ac;
        }
#endif
        if(!published){published=true;registerService();}
    }
    void setFastChargeAck(unsigned mask){setNum("HESFastChargeAck",int64_t(mask));}
    void stale(){
        if(published){setFlag("HESReadingStale",true);updateStatus();}
    }
};
OSDefineMetaClassAndStructors(AppleSmartBattery,IOPMPowerSource)

namespace {
// @map
struct BattWorkerCtx {
    Win smemW,mutexW,ipccW;
    QcomSmem smem;
    QcomSmemPartition part;
    QcomGlink glink;
    QcomGlinkChannel *ch;
    uint8_t *storage;
    bool up,waiting,announced,restarted;
    uint64_t opened,helloAt;
    unsigned helloDelay;
    int presenceRc,queryRc;
    unsigned cursor;
    hes::battery::Sample sample;
#ifdef HES_TYPEC
    hesusb::TypeC port;
    HesSoccpGrant grant;
    hesdp::Alt alt;
    hesdp::Connector connector;
    unsigned errorReport,altError;
    void reportPort(){
        const uint64_t oldPair=__atomic_load_n(&hesPortState,__ATOMIC_RELAXED);
        const uint64_t nextPair=connector.snapshot(port,alt);
        const unsigned next=unsigned(nextPair),old=unsigned(oldPair);
        const unsigned flags=(alt.subscribed?1u:0u) |
            (!alt.subscribed && alt.tries>=4 && !alt.inflight?2u:0u) |
            (alt.errors?4u:0u) | (port.wire.version?8u:0u) | (port.expires?16u:0u) |
            (port.compactReads?32u:0u) | (alt.derived?64u:0u) | (alt.notices?128u:0u);
        const uint64_t fields=(uint64_t(next)<<32)|flags;
        if(fields!=__atomic_load_n(&hesPortFlags,__ATOMIC_RELAXED))
            __atomic_store_n(&hesPortFlags,fields,__ATOMIC_RELEASE);
        if(nextPair!=oldPair){
            __atomic_store_n(&hesPortState,nextPair,__ATOMIC_RELEASE);
            if(old!=next)thread_wakeup(event_t(&hesPortState));
        }
        if(((nextPair^oldPair)>>32) || (alt.errors!=altError && !(alt.errors&(alt.errors-1)))){
            altError=alt.errors;
            char msg[96];
            snprintf(msg,sizeof msg,"MARK DAILY DPALT %u %u %u %u",next,unsigned(nextPair>>32),
                     unsigned(alt.subscribed),alt.errors);
            hes_record(msg);
        }
        if(old==next && (port.errors==errorReport ||
           (port.errors & (port.errors-1))))return;
        errorReport=port.errors;
        char line[112];
        if(port.errors || port.setupTried){
            snprintf(line,sizeof line,"MARK DAILY UCSI %u %u %u %u %u %u %u %u",
                     port.lastPhase,port.lastCommand,port.lastFault,port.lastFailure,
                     port.lastSize,port.lastRc,port.setupProgress(),port.errors);
            hes_record(line);
        }
        snprintf(line,sizeof line,"MARK DAILY TYPEC %u %u %u %u %u",
                 unsigned(hesusb::roleOf(next)),port.raw,hesusb::generationOf(next),port.wire.version,port.errors);
        hes_record(line);
    }
    void disconnectPort(){
        port.reset();alt.reset();grant={};
        reportPort();
    }
    void pollPort(uint64_t now){
        if(!up || !ch || !ch->up || (!announced && now-opened<1500))return;
        // Runs after qcom_glink_poll and before any sends, on the same
        // worker. A late INTENT is handled normally by the transport.
        hes_soccp_grant_tick(&grant,&ch->intent_asked,now);
        alt.tick(now);
        if(alt.bytes && qcom_glink_send(&glink,ch,alt.packet,alt.bytes)==QcomGlinkOk)
            alt.sent(now);
        port.tick(now,hesdp::Alt::connected(alt.mode));
        if(port.bytes){
            const int rc=qcom_glink_send(&glink,ch,port.packet,port.bytes);
            if(rc==QcomGlinkOk)port.sent();
            else port.queueRc=unsigned(rc);
        }
        reportPort();
    }
#endif
#ifdef HES_HONOR_QBG
    hes::battery::GaugeStartup startup;
#endif
#ifdef HES_FAST_CHARGE
    hes::battery::FastCharge fastCharge;
    unsigned dcCursor=0;
    bool dcWaiting=false;
    uint64_t dcDeadline=0;
    uint32_t lastScState=0,lastAdapterType=0;
    bool lastHaveSc=false,lastHaveAd=false;
    unsigned lastFcKey=~0u;
#endif
};
// @doorbell
void logBat(int pct,int status,int usb){
    char message[80];
    snprintf(message,sizeof message,"MARK DAILY BAT %d %d %d",pct,status,usb);
    hes_record(message);
}
void onSoccpState(void *ctx,QcomGlinkChannel *,int up){
    auto *c=static_cast<BattWorkerCtx *>(ctx);
#ifdef HES_TYPEC
    c->disconnectPort();
#endif
    c->up=up!=0;
    c->waiting=false;
    c->announced=false;
#ifdef HES_HONOR_QBG
    c->startup.disconnect();
#endif
#ifdef HES_FAST_CHARGE
    c->fastCharge.disconnect();
    c->dcCursor=0;c->dcWaiting=false;c->dcDeadline=0;
    c->lastScState=c->lastAdapterType=0;c->lastHaveSc=c->lastHaveAd=false;c->lastFcKey=~0u;
#endif
    c->restarted=true;
    c->opened=nowMs();
    c->helloAt=c->opened+250;
    c->helloDelay=25;
    c->presenceRc=c->queryRc=-1;
    c->cursor=hes::battery::Queries;
    c->sample={};
}
void onSoccpRx(void *ctx,QcomGlinkChannel *,const uint8_t *data,uint32_t n){
    auto *c=static_cast<BattWorkerCtx *>(ctx);
#ifdef HES_HONOR_QBG
    if(c->up && c->announced && c->startup.receive(data,n))return;
#endif
#ifdef HES_FAST_CHARGE
    if(c->up && c->announced && c->fastCharge.receive(data,n))return;
    if(c->up && c->dcWaiting){
        const uint32_t prop=c->dcCursor==0?hes::battery::scStateID:hes::battery::adapterTypeID;
        if(c->sample.telemetryResponse(prop,data,n)){
            c->lastScState=c->sample.scState;c->lastHaveSc=c->sample.haveScState;
            c->lastAdapterType=c->sample.adapterType;c->lastHaveAd=c->sample.haveAdapterType;
            c->dcWaiting=false;
            ++c->dcCursor;
            return;
        }
    }
#endif
#ifdef HES_TYPEC
    if(c->up && (c->alt.receive(data,n) || c->port.receive(data,n,nowMs())))return;
#endif
    if(c->up && c->waiting && c->sample.response(c->cursor,data,n)){
        c->waiting=false;
        c->cursor++;
    }
}
#ifdef HES_HONOR_QBG
// @packets
static_assert(sizeof(hesBatteryModel)==532 && sizeof(hesQbgProfile)==8020,
              "HES .117 model and config sizes");
#endif
bool connect(BattWorkerCtx *c){
    if(!mapWin(c->smemW,kSmemBase,kSmemSize) ||
       !mapWin(c->mutexW,kMutex3Base,0x1000) ||
       !mapWin(c->ipccW,kIpccBase,0x1000))return false;
// @connect
    return glinkOk;
}
void monitor(BattWorkerCtx *c){
    using namespace hes::battery;
    AppleSmartBattery *svc=nullptr;
    int last=-1;
    uint64_t start=nowMs(),due=start,deadline=0,lastGood=start,reportAt=0;
    bool scanning=false,stale=false;
#ifdef HES_FAST_CHARGE
    {
        unsigned fcFlag=1u;
        if(PE_parse_boot_argn("hes-fastchg",&fcFlag,sizeof fcFlag) && fcFlag==0u)
            c->fastCharge.enabled=false;
    }
#endif
#ifdef HES_TYPEC
    uint64_t supply=0;
    bool discard=false,confirm=false;
#endif
    unsigned activeQuery=Queries,previousMv=0;
    bool havePower=false;
    auto clearPower=[&](){
        if(havePower)if(auto *p=IOService::getPlatform())p->removeProperty("HESPowerSample");
        havePower=false;
    };
    Refresh refresh{};
    auto voltage=[&](unsigned mv){
        if(previousMv==mv)return;
        auto *platform=IOService::getPlatform();
        if(!platform)return;
        // This independent diagnostic must never create a power source.
        if(mv)platform->setProperty("HESBatteryMillivolts",mv,32);
        else platform->removeProperty("HESBatteryMillivolts");
        previousMv=mv;
    };
    for(;;){
        if(!c->glink.rx.data){
            uint32_t off=0,size=0;
            if(qcom_smem_find(&c->smem,&c->part,kItemRx,&off,&size)==QcomSmemOk && size>=64)
                qcom_glink_set_rx(&c->glink,c->smemW.va+off,size);
        }
        if(qcom_glink_poll(&c->glink)==QcomGlinkCorrupt || c->glink.broken){
            voltage(0);clearPower();
            if(svc)svc->stale();
#ifdef HES_TYPEC
            c->disconnectPort();
#endif
            logBat(-4,0,0);
            return;
        }
        // A callback in poll() can open a new session and set opened. Use
        // a later timestamp to avoid underflow through the link-up gate.
        const uint64_t now=nowMs();
#ifdef HES_TYPEC
        // One GLINK owner, one in-flight UCSI operation. Never hold the
        // PMIC thread waiting for USB reset, enumeration or a QBG response.
        c->pollPort(now);
        const auto currentSupply=c->port.supply();
        if(currentSupply!=supply){
            supply=currentSupply;
            // Retire the outstanding GET before starting over. BATTMGR
            // has no request cookie. In particular, a late ONLINE reply
            // must not complete the first GET of a different cable.
            discard=scanning;
            confirm=true;
            due=now+160;
            reportAt=0;
            refresh={};
            clearPower();
            if(svc && !stale){svc->stale();stale=true;last=-1;}
        }
#endif
#ifdef HES_HONOR_QBG
        auto &startup=c->startup;
        if(!scanning && !svc && c->up && c->announced && startup.wantProfile(now))
            startup.begin(GaugeStartup::Profile,now);
        if(startup.sending){
            // Retry only before enqueue. The 16 KiB TX ring fits one 8020
            // byte OEM message. The remote must grant an intent that large.
            if(startup.conflict){
                startup.sending=false;
                startup.result=-6;
            }else if(!c->up || !c->announced || now>=startup.until){
                startup.sending=false;
                startup.result=c->up && c->announced?-5:-4;
            }else{
                const QbgRegister registration{};
                const QbgUtc stamp(startup.clockUtc);
                const void *packet=&registration;
                unsigned bytes=sizeof registration;
                if(startup.stage==GaugeStartup::Clock){
                    packet=&stamp;bytes=sizeof stamp;
                }else if(startup.stage==GaugeStartup::Model){
                    packet=hesBatteryModel;bytes=sizeof hesBatteryModel;
                }else if(startup.stage==GaugeStartup::Profile){
                    packet=hesQbgProfile;bytes=sizeof hesQbgProfile;
                }
                const int rc=qcom_glink_send(&c->glink,c->ch,packet,bytes);
                if(rc==QcomGlinkAgain){IOSleep(8);continue;}
                startup.sending=false;
                if(rc==QcomGlinkOk){
                    startup.pending=true;
                    startup.until=now+500;
                }else startup.result=-1;
            }
        }
        if(startup.pending && now>=startup.until){
            startup.pending=false;
            startup.result=-3;
        }
        if(startup.pending){IOSleep(8);continue;}
        auto reportQbg=[&](){
            char line[80];
            snprintf(line,sizeof line,"MARK DAILY QBG %d %u %u",startup.lastResult,1u,unsigned(sizeof(QbgBase)));
            hes_record(line);
            snprintf(line,sizeof line,"MARK DAILY QSYNC %d %d %d",
                     startup.conflict?-1:int(startup.detected),startup.modelResult,startup.profileResult);
            hes_record(line);
        };
        if(startup.result){
            const bool acknowledged=startup.result==1;
            uint64_t rtc=0;
#ifdef HES_TYPEC
            if(acknowledged && startup.stage==GaugeStartup::Base)rtc=hes_rtc_gauge_utc();
#endif
            startup.finish(now,rtc);
            reportQbg();
            // The next scan always starts from an empty sample. A successful
            // config ACK cannot itself publish a charge level.
            if(acknowledged){due=now+1000;reportAt=0;refresh={};}
            if(startup.sending || startup.wantProfile(now))continue;
        }
#endif
        if(c->restarted){
            c->restarted=false;
            scanning=false;
            due=now;reportAt=0;
            refresh={};
            voltage(0);clearPower();
        }
        if(!stale && now-lastGood>=45000){
            if(svc)svc->stale();
            refresh.published=false;
            stale=true;
            last=-1;
            logBat(-3,c->up,c->sample.mask);
        }
        if(!c->up){
            scanning=false;
            due=now;
            IOSleep(now-start<5000?20:250);
            continue;
        }
        if(!c->announced){
            // GLINK Again means the presence packet was never queued. A
            // late remote intent must not strand QBG for this whole boot.
            // After the initial grace period UCSI and GET keep progressing.
            if(now>=c->helloAt && !c->waiting){
                const LinkUp hello{};
                c->presenceRc=qcom_glink_send(&c->glink,c->ch,&hello,sizeof hello);
                c->announced=c->presenceRc==QcomGlinkOk;
                if(c->presenceRc==QcomGlinkAgain){
                    c->helloAt=now+c->helloDelay;
                    c->helloDelay=c->helloDelay<1000?c->helloDelay*2:2000;
                }else c->helloAt=UINT64_MAX;
                if(c->announced && !scanning && !svc)due=now;
            }
            if(now-c->opened<1500){IOSleep(25);continue;}
        }
#ifdef HES_TYPEC
        if(discard && (!scanning || !c->waiting || now>=deadline)){
            discard=scanning=c->waiting=false;
            c->cursor=Queries;
        }
#endif
        if(!scanning && now>=due){
            scanning=true;
            c->sample={};
            c->queryRc=-1;
            c->cursor=0;
            c->waiting=false;
            activeQuery=Queries;
        }
        if(scanning && c->cursor<Queries){
            // A response at the end of its slot still gives the following
            // property a full send window. Never skip that next GET.
            if(activeQuery==c->cursor && now>=deadline){
                c->waiting=false;
                c->cursor++;
            }
            bool skipDetails=now<reportAt;
#ifdef HES_HONOR_QBG
            // FG state is also part of the registration predicate. A
            // missed property must not turn log throttling into a 30 s
            // registration delay on the next otherwise healthy scan.
            if(!svc && !startup.attempted)skipDetails=false;
#endif
            if(c->cursor>=FgState && (c->sample.ready() || skipDetails))c->cursor=Queries;
            if(activeQuery!=c->cursor){
                activeQuery=c->cursor;
                deadline=now+500;
            }
            Packet p;
            unsigned size=query(c->cursor,p);
            if(!c->waiting && size){
                int rc=qcom_glink_send(&c->glink,c->ch,&p,size);
                if(c->cursor==Gauge)c->queryRc=rc;
                if(rc==QcomGlinkOk){
                    c->waiting=true;
                    deadline=now+500;
                }
            }
        }
        if(scanning && c->cursor==Queries){
            scanning=false;
            const auto &s=c->sample;
            const bool dark=__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)!=0;
            const unsigned pause=refresh.pauseMs(s,dark);
            voltage(s.millivolts());
            // A single record belongs to one completed GET round. Do not
            // combine fields from opposite sides of a disconnect or reset.
            // USB is in microvolts and microamps. Battery current stays raw.
            {
                char line[96];
                const bool input=s.stableUsb() && s.value[Usb];
                int n=snprintf(line,sizeof line,"MARK DAILY POWER %u %u %d %d %u %d %d %d",
                    unsigned(now),s.powerFlags(dark),s.ready()?int(s.percent()):-1,s.remainingMah(),
                    s.millivolts(),s.has(Current)?s.value[Current]:INT32_MIN,
                    input && s.has(UsbVoltage)?s.value[UsbVoltage]:-1,
                    input && s.has(UsbCurrent)?s.value[UsbCurrent]:-1);
                if(n>0 && unsigned(n)<sizeof line){
                    hes_record(line);
                    if(auto *p=IOService::getPlatform()){
                        p->setProperty("HESPowerSample",line+sizeof("MARK DAILY POWER ")-1);
                        havePower=true;
                    }
                }else clearPower();
            }
            if(now>=reportAt){
                char line[112];
#ifdef HES_HONOR_QBG
                // EP0 can lose a one-shot marker. Repeat the outcome with
                // the existing gauge report, never the registration itself.
                if(startup.lastResult && !s.ready())reportQbg();
#endif
#if defined(HES_TYPEC) && defined(HES_HONOR_QBG)
                snprintf(line,sizeof line,"MARK DAILY RTC %u %d",hes_rtc_status(),startup.clockResult);
                hes_record(line);
#endif
                snprintf(line,sizeof line,"MARK DAILY GAUGERX %d %d %u %u %u %u %u",
                         c->presenceRc,c->queryRc,s.gaugeBytes,s.gaugeSizeSeen,s.rawSoc,s.rawCounter,s.rawFull);
                hes_record(line);
                if(s.gaugeBytes==532 && s.gaugeSizeSeen==gaugeSize){
                    const auto &w=s.gaugeWords;
                    snprintf(line,sizeof line,"MARK DAILY GAUGERAW0 %d %d %d %d %d %d",
                             w[0],w[1],w[2],w[3],w[4],w[5]);
                    hes_record(line);
                    snprintf(line,sizeof line,"MARK DAILY GAUGERAW1 %d %d %d %d %d %d",
                             w[6],w[7],w[8],w[9],w[10],w[11]);
                    hes_record(line);
                }
                snprintf(line,sizeof line,"MARK DAILY PACK %d %d %d %d %d",s.value[Capacity],
                         s.value[Design],s.value[Full],s.value[Counter],s.value[Voltage]);
                hes_record(line);
                snprintf(line,sizeof line,"MARK DAILY FG %u %d %u %u %u",
                         unsigned(s.haveState),s.fgState,s.millivolts(),unsigned(s.placeholder()),pause);
                hes_record(line);
                if(!s.ready()){
                    snprintf(line,sizeof line,"MARK DAILY FGCC %u %d %u %u",
                             unsigned(s.haveCc),s.ccValue,s.rawCounter,s.rawFull);
                    hes_record(line);
                }
            }
            if(s.ready()){
                if(!svc){
                    svc=OSTypeAlloc(AppleSmartBattery);
                    if(!svc || !svc->init() || !svc->attach(IOService::getPlatform())){
                        if(svc)svc->release();
                        svc=nullptr;
                        if(now>=reportAt){logBat(-5,0,0);reportAt=now+30000;}
                        // The same monitor also services Type-C. Keep it
                        // running while the power-source provider is late.
                        due=now+3000;
                        continue;
                    }
                }
#ifdef HES_FAST_CHARGE
                if(c->lastHaveSc){c->sample.haveScState=true;c->sample.scState=c->lastScState;}
                if(c->lastHaveAd){c->sample.haveAdapterType=true;c->sample.adapterType=c->lastAdapterType;}
                c->fastCharge.observe(s,now);
                if(svc)svc->setFastChargeAck(c->fastCharge.ackMask);
                {
                    const unsigned usbMv=s.stableUsb() && s.value[Usb] && s.has(UsbVoltage) && s.value[UsbVoltage]>0 ? unsigned(s.value[UsbVoltage])/1000u : 0u;
                    const unsigned usbMa=s.stableUsb() && s.value[Usb] && s.has(UsbCurrent) && s.value[UsbCurrent]>0 ? unsigned(s.value[UsbCurrent])/1000u : 0u;
                    const unsigned watts=adapterWatts(s);
                    const unsigned fcKey=(c->fastCharge.ackMask<<20)|(c->fastCharge.errMask<<16)|(c->lastScState<<8)|(watts&255u);
                    if(fcKey!=c->lastFcKey || now>=reportAt){
                        c->lastFcKey=fcKey;
                        char fcLine[96];
                        snprintf(fcLine,sizeof fcLine,"MARK DAILY FASTCHG %x %x %u %u %u %u %u",
                                 c->fastCharge.ackMask,c->fastCharge.errMask,c->lastScState,
                                 c->lastAdapterType,usbMv,usbMa,watts);
                        hes_record(fcLine);
                    }
                    if(s.stableUsb() && s.value[Usb] && c->dcCursor>=2u)c->dcCursor=0u;
                    else if(s.stableUsb() && !s.value[Usb]){c->dcCursor=0u;c->lastScState=c->lastAdapterType=0;c->lastHaveSc=c->lastHaveAd=false;}
                }
#endif
                if(refresh.publish(s,now,dark))svc->publish(s);
                const int key=s.percent()*32+s.value[Status]*2+s.value[Usb]+(s.gaugeFull?16:0);
                if(key!=last || now>=reportAt){
                    logBat(s.percent(),s.value[Status],s.value[Usb]);
                    char line[80];
                    snprintf(line,sizeof line,"MARK DAILY GAUGE %d %d %u",
                             s.gaugeFull?int(s.gaugeSoc):-1,s.has(Capacity)?s.value[Capacity]:-1,s.gaugeFull);
                    hes_record(line);
                    reportAt=now+30000;
                }
                last=key;
                lastGood=now;
                stale=false;
            }else if(now>=reportAt){
                logBat(-6,c->sample.mask,c->up);
                reportAt=now+30000;
            }
            due=now+pause;
#ifdef HES_TYPEC
            // PMIC ONLINE can lag the PD negotiation. One follow-up scan
            // catches that case without changing steady-state poll rates.
            if(confirm){confirm=false;if(pause>1000)due=now+1000;}
#endif
#ifdef HES_FAST_CHARGE
        if(c->fastCharge.timeout(now)){
            char fcLine[96];
            snprintf(fcLine,sizeof fcLine,"MARK DAILY FASTCHG %x %x %u %u %u %u %u",
                     c->fastCharge.ackMask,c->fastCharge.errMask,c->lastScState,
                     c->lastAdapterType,0u,0u,0u);
            hes_record(fcLine);
        }
        if(c->dcWaiting && now>=c->dcDeadline){
            c->dcWaiting=false;
            ++c->dcCursor;
        }
        if(!scanning && !c->waiting && !c->dcWaiting && c->up && c->announced
#ifdef HES_HONOR_QBG
           && !c->startup.sending && !c->startup.pending
#endif
        ){
            if(c->fastCharge.sending){
                const auto fcPkt=c->fastCharge.packet();
                const int rc=qcom_glink_send(&c->glink,c->ch,&fcPkt,sizeof fcPkt);
                if(rc==QcomGlinkOk)c->fastCharge.sent(now);
                else if(rc!=QcomGlinkAgain)c->fastCharge.sendFailed();
            }else if(!c->fastCharge.pending && c->dcCursor<2u && c->sample.stableUsb() && c->sample.value[Usb]){
                Packet dpkt;
                const uint32_t prop=c->dcCursor==0?scStateID:adapterTypeID;
                const unsigned dlen=oemGetQuery(prop,dpkt);
                const int rc=qcom_glink_send(&c->glink,c->ch,&dpkt,dlen);
                if(rc==QcomGlinkOk){c->dcWaiting=true;c->dcDeadline=now+500;}
                else if(rc!=QcomGlinkAgain){++c->dcCursor;}
            }
        }
#endif
#ifdef HES_HONOR_QBG
            // Start only after a complete placeholder scan. No writes once
            // a real power source has been published.
#ifdef HES_PUBLIC_CI_QBG_RUNTIME
            if(!svc && hesQbgLoaded==1u && startup.needed(s,c->announced)){
#else
            if(!svc && startup.needed(s,c->announced)){
#endif
                startup.begin(GaugeStartup::Base,now);
                continue;
            }
#endif
        }
#ifdef HES_TYPEC
        IOSleep(scanning || c->port.busy() || c->alt.busy()?8:125);
#else
        IOSleep(scanning?8:250);
#endif
    }
}
void batteryWorker(void *,wait_result_t){
    auto *c=static_cast<BattWorkerCtx *>(IOMallocZero(sizeof(BattWorkerCtx)));
    if(c && connect(c))monitor(c);
    else logBat(-2,0,0);
    if(c){
        if(c->storage)IOFree(c->storage,4096);
        OSSafeReleaseNULL(c->ipccW.map);
        OSSafeReleaseNULL(c->mutexW.map);
        OSSafeReleaseNULL(c->smemW.map);
        IOFree(c,sizeof(*c));
    }
    thread_terminate(current_thread());
}
}
extern "C" void hes_battery_start(){
    void *handle=OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if(!handle){logBat(-1,1,0);return;}
    hes_battery_static_init();
    if(OSMetaClass::postModLoad(handle)!=0){logBat(-1,2,0);return;}
    thread_t t=nullptr;
    if(kernel_thread_start(batteryWorker,nullptr,&t)==KERN_SUCCESS)thread_deallocate(t);
    else logBat(-1,3,0);
}
