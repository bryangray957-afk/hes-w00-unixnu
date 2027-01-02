// HES-W00 .117 qti_battery_charger, adsp_battery and adsp_fuelgauge_mod.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace hes { namespace battery {
enum Field : unsigned {
    Status, Present, Capacity, Usb, Voltage, Temp, Cycles, Counter, Design, Full,
    Current, UsbVoltage, UsbCurrent, UsbEnd, Fields
};
struct Read { uint32_t op, id; };
constexpr Read reads[] = {
    {0x30,0}, {0x30,2}, {0x30,4}, {0x32,0}, {0x30,7}, {0x30,12},
    {0x30,13}, {0x30,14}, {0x30,16}, {0x30,17},
    // .117 qti_battery_charger.ko battery_prop_map[9] and
    // usb_prop_map[1,3,0]. Only GETs. Bracket the pair with ONLINE.
    {0x30,9}, {0x32,1}, {0x32,3}, {0x32,0}
};
static_assert(sizeof reads/sizeof *reads==Fields, "one query per field");
struct Packet {uint32_t owner,type,op,a,b,c;};
static_assert(sizeof(Packet)==24,"BATTMGR message");
// .117 adsp_battery_update_work asks for a 48-byte property. As on
// honor-ylp-linux, it is returned in a fixed 512-byte OEM data area.
constexpr unsigned Gauge=Fields,FgState=Fields+1,CcValue=Fields+2,Queries=Fields+3;
constexpr unsigned gaugeOwner=0x800e,gaugeGet=0x10000,gaugeID=7,gaugeSize=48;
// .117 adsp_battery_get_fg_state. A separate diagnostic word, never SOC.
constexpr unsigned stateID=0x18,stateSize=4;
// adsp_fg_get_ccvalue uses 0x29 + role. .117 has exactly one role, zero.
// Preserve this signed diagnostic without assuming its unit or initial value.
constexpr unsigned ccID=0x29;
// .117 honor_oem_glink::hihonor_oem_glink_sync_work. The AP link-up
// event is 0x51 here (YLP uses 0x4e).
struct LinkUp {
    uint32_t owner=gaugeOwner,type=1,op=0x10002,event=0x51,data[128]={};
};
static_assert(sizeof(LinkUp)==528,"OEM link notification");
constexpr unsigned designMah=10000; // HES-W00 Android charge_full_design, not present charge
inline bool request(unsigned field,Packet &p) {
    if(field>=Fields)return false;
    p={32778,1,reads[field].op,0,reads[field].id,0};
    return true;
}
inline unsigned query(unsigned field,Packet &p){
    if(field==Gauge || field==FgState || field==CcValue){
        p={gaugeOwner,1,gaugeGet,field==Gauge?gaugeID:field==FgState?stateID:ccID,
           field==Gauge?gaugeSize:stateSize,0};
        return 20; // GET has only property and size after the common header.
    }
    return request(field,p)?sizeof(p):0;
}
inline bool valid(unsigned field, int32_t v){
    switch(field){
        case Status:return v>=1 && v<=4;
        case Present:case Usb:case UsbEnd:return v==0 || v==1;
        case Current:return v>=-20000000 && v<=20000000; // signed raw, no unit assumption
        case UsbVoltage:return v>=3500000 && v<=22000000;
        case UsbCurrent:return v>=0 && v<=10000000;
        case Capacity:return v>=0 && v<=10000;
        case Voltage:return v>=2500000 && v<=5000000;
        case Temp:return v>=-4000 && v<=10000;
        case Cycles:return v>=0 && v<=20000;
        case Counter:return v>=0 && v<=20000000;
        case Full:case Design:return v>=1000000 && v<=20000000;
        default:return false;
    }
}
struct Sample {
    unsigned mask;
    int32_t value[Fields];
    unsigned gaugeSoc,gaugeCounter,gaugeFull;
    unsigned gaugeBytes,gaugeSizeSeen,rawSoc,rawCounter,rawFull;
    // The 12 words of .117 bat_update only. Never sample the OEM padding.
    int32_t gaugeWords[gaugeSize/4];
    int32_t fgState,ccValue;
    bool haveState,haveCc;
    uint32_t scState,adapterType;
    bool haveScState,haveAdapterType;
    bool has(unsigned f) const {return f<Fields && (mask & (1u<<f));}
    bool telemetryResponse(uint32_t prop,const uint8_t *data,size_t bytes){
        if(!data || bytes!=532)return false;
        auto word=[&](unsigned off){
            uint32_t v;
            memcpy(&v,data+off,sizeof v);
            return v;
        };
        if(word(0)!=gaugeOwner || word(4)!=1 || word(8)!=gaugeGet || word(12)!=prop)return false;
        const bool ok=word(528)==stateSize;
        if(prop==0x30au){
            haveScState=ok;
            scState=ok?word(16):0;
            return true;
        }
        if(prop==0x314u){
            haveAdapterType=ok;
            adapterType=ok?word(16):0;
            return true;
        }
        return false;
    }
    // Ignore unrelated, unsolicited and out-of-order messages. A matching
    // error ends just this query, without copying forward a stale value.
    bool response(unsigned field,const uint8_t *data,size_t bytes){
        if(field==Gauge || field==FgState || field==CcValue){
            if(!data || bytes<16)return false;
            auto word=[&](unsigned off){
                uint32_t v;
                memcpy(&v,data+off,sizeof v);
                return v;
            };
            if(word(0)!=gaugeOwner || word(4)!=1 || word(8)!=gaugeGet)return false;
            if(field==CcValue){
                if(word(12)!=ccID || bytes!=532)return false;
                haveCc=word(528)==stateSize;
                ccValue=haveCc?int32_t(word(16)):0;
                return true;
            }
            if(field==FgState){
                if(word(12)!=stateID || bytes!=532)return false;
                haveState=word(528)==stateSize;
                fgState=haveState?int32_t(word(16)):0;
                return true;
            }
            if(word(12)!=gaugeID)return false;
            gaugeBytes=unsigned(bytes);
            if(bytes!=532)return false;
            gaugeSoc=gaugeCounter=gaugeFull=0;
            // .117 adsp_battery_update_work copies 48 bytes to +0x858.
            // Its bat_update format reads e,cap,fc,rm at +0x858, +0x85c,
            // +0x86c, +0x878. The GLINK response has a 16-byte prefix.
            // OEM FC/RM use mAh. BATTMGR uses microampere-hours.
            unsigned soc=rawSoc=word(16+4),counter=rawCounter=word(16+32),full=rawFull=word(16+20);
            gaugeSizeSeen=word(528);
            if(gaugeSizeSeen==gaugeSize)memcpy(gaugeWords,data+16,gaugeSize);
            else memset(gaugeWords,0,sizeof gaugeWords);
            // HES reports the same 4000 mAh placeholder through both endpoints
            // while its gauge is unconfigured, sometimes with a plausible RM.
            if(gaugeSizeSeen==gaugeSize && gaugeWords[0]==1 && soc<=10000 && full>=1000 && full<=20000 &&
               full!=4000 && counter<=full){
                gaugeSoc=soc;gaugeCounter=counter;gaugeFull=full;
            }
            return true;
        }
        if(!data || field>=Fields || bytes!=sizeof(Packet))return false;
        Packet p;
        memcpy(&p,data,sizeof p);
        if(p.owner!=32778 || p.type!=1 || p.op!=reads[field].op || p.a!=reads[field].id)return false;
        auto v=static_cast<int32_t>(p.b);
        mask&=~(1u<<field);
        value[field]=0;
        if(!p.c && valid(field,v)){
            value[field]=v;
            mask|=1u<<field;
        }
        return true;
    }
    // The secondary supply reports a dummy battery until SoCCP has data.
    // Verify the pack identity, never blacklist a real 50% reading.
    bool secondary() const {
        // A model ACK can change the capacity limits before SOC has
        // started. Do not let a matching pair of dummy readings through.
        if(gaugeSizeSeen==gaugeSize && rawFull==4000 && rawSoc==5000 &&
           rawCounter==2000 && value[Capacity]==5000)return false;
        return has(Design) && value[Design]==int32_t(designMah*1000u) &&
               has(Full) && value[Full]!=4000000 && has(Capacity);
    }
    bool ready() const {
        // Require both ONLINE replies, even when the gauge itself is valid.
        // An expired or rejected final GET cannot establish a stable supply.
        if(!has(Status)||!has(Present)||(!gaugeFull&&!secondary())||!stableUsb()||!value[Present])return false;
        return value[Status]!=1 || value[Usb]!=0;
    }
    unsigned percent() const {
        if(gaugeFull)return gaugeSoc/100u; // .117 battery_psy_get_prop
        return unsigned(value[Capacity]+50)/100u;
    }
    bool charging() const {return value[Usb] && value[Status]==1;}
    bool full() const {return value[Status]==4;}
    int capable() const {return !value[Usb]?0:charging()?1:-1;}
    unsigned millivolts() const {
        return has(Present) && value[Present] && has(Voltage)?unsigned(value[Voltage])/1000u:0;
    }
    bool placeholder() const {
        return !ready() && has(Present) && value[Present] && has(Design) && has(Full) && value[Design]==4000000 &&
               value[Full]==4000000 && gaugeSizeSeen==gaugeSize && rawFull==4000;
    }
    bool stableUsb() const {
        return has(Usb) && has(UsbEnd) && value[Usb]==value[UsbEnd];
    }
    // Keep the valid-voltage diagnostic separate from the SOC source.
    // A placeholder can carry a real VBUS reading, but never a real SOC.
    int remainingMah() const {
        if(!ready())return -1;
        if(gaugeFull)return int(gaugeCounter);
        if(!has(Counter) || value[Counter]>value[Full])return -1;
        return int(mah(Counter));
    }
    unsigned powerFlags(bool dark) const {
        return unsigned(stableUsb()) | (stableUsb() && value[Usb]?2u:0u) |
               (ready()?4u:0u) | (placeholder()?8u:0u) | (dark?16u:0u) |
               (ready() && charging()?32u:0u) | (ready() && gaugeFull?64u:0u) |
               (has(Status)?unsigned(value[Status])<<7:0u);
    }
    unsigned mah(unsigned f) const {
        if(f==Design)return designMah;
        if(gaugeFull && f==Counter)return gaugeCounter;
        if(gaugeFull && f==Full)return gaugeFull;
        return f<Fields ? unsigned(value[f]+500)/1000u : 0;
    }
};
// .117 adsp_charge.ko direct-charge telemetry & enable properties.
constexpr unsigned scStateID=0x30au,adapterTypeID=0x314u;
constexpr unsigned fastChgProps[]={0x101u,0x11cu,0x300u};
constexpr unsigned fastChgCount=sizeof(fastChgProps)/sizeof(fastChgProps[0]);
struct OemSetU32 {
    uint32_t owner=gaugeOwner,type=1,op=0x10001u,property=0,value=0;
    uint8_t padding[508]={};
    uint32_t used=4;
    OemSetU32()=default;
    OemSetU32(uint32_t prop,uint32_t val):property(prop),value(val){}
};
static_assert(sizeof(OemSetU32)==532,"Honor OEM SET u32 layout");
inline unsigned oemGetQuery(uint32_t prop,Packet &p){
    p={gaugeOwner,1,gaugeGet,prop,stateSize,0};
    return 20;
}
struct FastCharge {
    enum Step : unsigned { Idle, Sending, Waiting };
    Step step=Idle;
    bool enabled=true,active=false,sending=false,pending=false;
    unsigned index=0,ackMask=0,errMask=0,inFlightProp=0,lastReportKey=0;
    uint64_t until=0;
    static bool safe(const Sample &s){
        if(!s.stableUsb() || !s.value[Usb])return false;
        if(!s.has(Present) || !s.value[Present])return false;
        if(!s.has(Voltage) || s.value[Voltage]<3300000 || s.value[Voltage]>4550000)return false;
        if(!s.has(Temp) || s.value[Temp]<0 || s.value[Temp]>450)return false;
        return true;
    }
    void reset(){
        step=Idle;active=false;sending=false;pending=false;
        index=0;ackMask=0;errMask=0;inFlightProp=0;until=0;
    }
    void disconnect(){
        reset();
    }
    void observe(const Sample &s,uint64_t now){
        if(!enabled)return;
        if(s.stableUsb() && !s.value[Usb]){
            reset();
            return;
        }
        if(!safe(s) || sending || pending || index>=fastChgCount)return;
        active=true;
        inFlightProp=fastChgProps[index];
        step=Sending;sending=true;pending=false;until=now+500;
    }
    OemSetU32 packet() const {
        return OemSetU32(inFlightProp,1u);
    }
    void sent(uint64_t now){
        sending=false;pending=true;step=Waiting;until=now+500;
    }
    void sendFailed(){
        if(index<fastChgCount)errMask|=1u<<index;
        sending=false;pending=false;step=Idle;inFlightProp=0;until=0;
        ++index;
    }
    bool timeout(uint64_t now){
        if(!pending || now<until)return false;
        if(index<fastChgCount)errMask|=1u<<index;
        pending=false;step=Idle;inFlightProp=0;until=0;
        ++index;
        return true;
    }
    bool receive(const uint8_t *data,unsigned n){
        if(!pending || !data || n!=16)return false;
        uint32_t words[4];
        memcpy(words,data,sizeof words);
        if(words[0]!=gaugeOwner || words[1]!=1 || words[2]!=0x10001u)return false;
        if(index<fastChgCount){
            if(words[3]==0)ackMask|=1u<<index;
            else errMask|=1u<<index;
        }
        pending=false;step=Idle;inFlightProp=0;until=0;
        ++index;
        return true;
    }
    bool complete() const {return index>=fastChgCount;}
};
inline unsigned adapterWatts(const Sample &s){
    if(!s.stableUsb() || !s.value[Usb] || !s.has(UsbVoltage) || !s.has(UsbCurrent))return 0;
    if(s.value[UsbVoltage]<=0 || s.value[UsbCurrent]<=0)return 0;
    const uint64_t w=(uint64_t(uint32_t(s.value[UsbVoltage]))*uint64_t(uint32_t(s.value[UsbCurrent])))/1000000000000ull;
    return w>150ull?150u:unsigned(w);
}
#ifdef HES_HONOR_QBG
// .117 adsp_fg_probe builds base_cfg0 at device+0x238. Its work item
// starts at +0x10. adsp_fg_glink_sync_work sends item+0x228, 80 bytes.
// No external gauge, GPIO or factory-mode flags. The profile is sent
// separately, only on the primary QBG detection event for this unit.
struct QbgBase {
    char instance[20]="noic";
    uint32_t irq=0,bus=0,sid=0,pmic=0,slave=0,base=0,pins=0,gpio=0,power=0;
    uint32_t role=0,qbg=1,rsense=2,startup=0,comm=0,upgrade=0;
};
static_assert(sizeof(QbgBase)==80 && offsetof(QbgBase,role)==56 &&
              offsetof(QbgBase,qbg)==60 && offsetof(QbgBase,rsense)==64 &&
              offsetof(QbgBase,startup)==68,".117 base_cfg0 layout");
// honor_oem_glink.ko hihonor_oem_glink_oem_set_prop, command 0x10001.
struct QbgRegister {
    uint32_t owner=gaugeOwner,type=1,op=0x10001,property=1;
    QbgBase cfg{};
    uint8_t padding[512-sizeof(QbgBase)]{};
    uint32_t used=sizeof(QbgBase);
};
static_assert(sizeof(QbgRegister)==532 && offsetof(QbgRegister,cfg)==16 &&
              offsetof(QbgRegister,used)==528,".117 OEM registration");
// .117 adsp_battery_dts_glink_sync_work sets property 0x32 to
// timespec64.tv_sec. Use the same 532-byte envelope as the model.
// No RTC writes or OEM persistent time, charging or calibration commands.
struct QbgUtc {
    uint32_t owner=gaugeOwner,type=1,op=0x10001,property=0x32;
    uint32_t low,high;
    uint8_t padding[504]{};
    uint32_t used=8;
    explicit QbgUtc(uint64_t seconds):low(uint32_t(seconds)),high(uint32_t(seconds>>32)){}
};
static_assert(sizeof(QbgUtc)==532 && offsetof(QbgUtc,low)==16 && offsetof(QbgUtc,used)==528,
              ".117 base time layout");
struct GaugeStartup {
    enum Stage : unsigned { Idle, Base, Clock, Model, Profile };
    Stage stage;
    bool attempted,sending,pending;
    bool detected,conflict,disconnected;
    uint64_t until,profileUntil;
    int result,lastResult,modelResult,profileResult,clockResult;
    uint64_t clockUtc;
    void begin(Stage next,uint64_t now){
        if(next==Base)attempted=true;
        stage=next;
        sending=true;
        until=now+500;
    }
    void disconnect(){
        // ACKs lack a transaction ID. Do not carry forward an old detection
        // or repeat a posted operation on a later GLINK session.
        detected=false;
        conflict=false;
        profileUntil=0;
        if(attempted)disconnected=true;
        if(sending || pending || result){
            sending=pending=false;
            result=-4;
        }
    }
    bool wantProfile(uint64_t now) const {
        return detected && !conflict && !disconnected && stage==Model &&
               modelResult==1 && !sending && !pending && !result && now<profileUntil;
    }
    void finish(uint64_t now,uint64_t rtc=0){
        const int rc=result;
        result=0;
        if(stage==Base){
            lastResult=rc;
            if(rc==1 && !disconnected && !conflict){
                if(rtc>=1767225600ull && rtc<0x967a0580ull){
                    clockUtc=rtc;
                    begin(Clock,now);
                }else begin(Model,now);
            }
        }else if(stage==Clock){
            clockResult=rc;
            clockUtc=0;
            // Same opcode as Model. If a posted request times out, do not
            // let its late reply count towards any subsequent command.
            if((rc==1 || rc==-2 || rc==-5 || rc==-1) && !disconnected && !conflict)
                begin(Model,now);
        }else if(stage==Model){
            modelResult=rc;
            if(rc==1)profileUntil=now+15000;
        }else if(stage==Profile)profileResult=rc;
    }
    bool needed(const Sample &s,bool announced)const{
        return !attempted && !conflict && announced && s.stableUsb() && s.placeholder() && s.haveState && !s.fgState &&
               s.gaugeWords[0]==1 && s.rawSoc==5000 && s.rawCounter==2000 &&
               s.has(Capacity) && s.value[Capacity]==5000 && s.has(Voltage);
    }
    bool receive(const uint8_t *data,unsigned n){
        if(!data || (n!=16 && n!=528))return false;
        uint32_t words[4];
        memcpy(words,data,sizeof words);
        if(words[0]!=gaugeOwner)return false;
        // .117 adsp_fg_event_notify_callback maps 0x104 to qbg, 0x106
        // to noic. Only the primary role is present in the HES device tree.
        if(n==528 && words[2]==0x10002 && (words[1]==1 || words[1]==2)){
            const unsigned event=words[3];
            if(event<0x101 || event>0x109 || event==0x105)return false;
            uint32_t role;
            memcpy(&role,data+16,sizeof role);
            if(event!=0x104 || role!=0)conflict=true;
            else detected=true;
            return true;
        }
        const uint32_t expected=stage==Profile?0x10003u:0x10001u;
        if(n!=16 || !pending || words[1]!=1 || words[2]!=expected)return false;
        pending=false;
        result=words[3]==0?1:-2;
        return true;
    }
};
#endif
// SoCCP activity is independent of screen state. Only coalesce known
// placeholder scans. Transient errors retain the short recovery interval.
struct Refresh {
    unsigned repeats,unstable;
    uint64_t publishedAt;
    unsigned previous;
    bool published;
    unsigned pauseMs(const Sample &s,bool dark){
        if(!s.stableUsb()){
            // Two short retries after a transition. Sustained transport
            // trouble must not turn into continuous battery polling.
            repeats=0;
            if(unstable<2){++unstable;return 400;}
            return 3000;
        }
        unstable=0;
        if(!s.placeholder()){repeats=0;return s.ready()?10000:3000;}
        if(repeats<4)++repeats;
        if(repeats<4)return 3000;
        return dark?30000:10000;
    }
    bool publish(const Sample &s,uint64_t now,bool dark){
        if(!s.ready())return false;
        // State, source, or optional field availability changed. Never wait
        // out a cable transition, warning, stale recovery or a missing key.
        const unsigned key=(((s.mask&((1u<<Current)-1))<<12)|(s.gaugeFull?2048u:0u)|
                           (s.percent()<<4)|(unsigned(s.value[Status])<<1)|unsigned(s.value[Usb]));
        if(published && previous==key && dark && now>=publishedAt && now-publishedAt<30000)
            return false;
        previous=key;
        publishedAt=now;
        published=true;
        return true;
    }
};
}}
