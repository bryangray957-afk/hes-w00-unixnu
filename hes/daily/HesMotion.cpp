// HES-W00 .117 BMI3x0. ADSP/IPCRTR never calls back into HID.
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include "HesMotion.h"
#include "HesRgb.h"
#include "HesSensorRoutes.h"
extern "C" {
#include "QcomQrtr.h"
QcomQrtr *sheng_qrtr_handle(void);
int sheng_qrtr_register_port(uint32_t,uint32_t,uint32_t,QcomQrtrReceive,void *);
void sheng_qrtr_set_service_hook(QcomQrtrServiceEvent,void *);
int sheng_qrtr_send_data(uint32_t,uint32_t,uint32_t,const uint8_t *,uint32_t);
extern unsigned hes_panel_dark;
extern volatile int32_t native_fastrpc_stats[16];
extern volatile int32_t native_tftp_stats[8];
extern unsigned hes_sensor_io[12];
bool hes_motion_hid(unsigned,const void *,unsigned);
void hes_record(const char *);
}
namespace {
using namespace hes::motion;
Group state;
IOSimpleLock *motionGate;
unsigned ticket,display,frames[Count],failed[Count],bad,registered;
unsigned rejects[unsigned(Reject::Count)]{};
unsigned driving;
struct ImuEvents {
    unsigned configs,empty,notices,faults,rejected,last,stale,inactive;
    void count(const Message &m){
        configs+=m.configs;empty+=unsigned(m.empty);notices+=m.notices;
        if(m.fault){
            if(m.response)++rejected;else ++faults;
            last=m.code;
        }
    }
} imu;
bool motionPorts;
bool magPortReady;
uint64_t millis(){
    uint64_t ns=0;
    absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
    return ns/1000000;
}
void wakeMotion(){
    __atomic_add_fetch(&ticket,1u,__ATOMIC_RELEASE);
    thread_wakeup(event_t(&ticket));
}
#include "HesRgbWorker.inc"
void service(void *,QcomQrtr *,uint32_t id,uint32_t instance,uint32_t node,uint32_t port,int added){
    if(id!=QSH_SNS_CLIENT_SVC_ID)return;
    IOSimpleLockLock(motionGate);
    const bool changed=state.link(node,port,instance,added!=0);
    if(changed)lamps.link();
    IOSimpleLockUnlock(motionGate);
    if(changed)wakeMotion();
}
void receive(void *,QcomQrtr *,uint32_t port,uint32_t node,uint32_t remote,const uint8_t *data,uint32_t length){
    unsigned k=kindOfPort(port);
    if(k>=Count)return;
    Message m{};
    Reject why=Reject::Envelope;
    if(!decode(k,data,length,m,&why)){
        if(why!=Reject::Count)__atomic_add_fetch(&rejects[unsigned(why)],1u,__ATOMIC_RELAXED);
        __atomic_add_fetch(&bad,1u,__ATOMIC_RELAXED);
        return;
    }
    uint64_t now=millis();
    IOSimpleLockLock(motionGate);
    bool notify=state.rx(k,node,remote,m,now);
    if(notify){
        imu.count(m);
        const Channel &c=state.ch[k];
        if(m.ready && !same(c.id,m.src))++imu.stale;
        else if(m.ready && (!c.active || c.pending==Op::Stop))++imu.inactive;
    }
    IOSimpleLockUnlock(motionGate);
    if(notify)wakeMotion();
}
void handle(unsigned k){
    const bool dark=__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)!=0;
    uint64_t now=millis();
    Sample sample{};
    IOSimpleLockLock(motionGate);
    if(!state.online){IOSimpleLockUnlock(motionGate);return;}
    Channel &c=state.ch[k];
    const unsigned node=state.node,port=state.port,epoch=state.epoch;
    const auto source=c.id;
    bool report=c.take(dark,sample);
    Action a=c.step(now,dark);
    IOSimpleLockUnlock(motionGate);
    if(a.op!=Op::None){
        uint8_t wire[192];
        const size_t bytes=encode(k,a.op,a.id,a.us,a.txn,wire,sizeof wire);
        if(!bytes || sheng_qrtr_send_data(portOf(k),node,port,wire,uint32_t(bytes))){
            Message fault{};
            fault.response=a.txn;fault.fault=true;
            IOSimpleLockLock(motionGate);
            if(epoch==state.epoch)c.reply(fault,now);
            IOSimpleLockUnlock(motionGate);
        }
    }
    if(!report)return;
    IOSimpleLockLock(motionGate);
    const bool live=state.online && epoch==state.epoch && same(c.id,source) && !c.replacing;
    IOSimpleLockUnlock(motionGate);
    if(!live)return;
    bool ok=false;
    if(!__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)){
        ok=hes_motion_hid(k,&sample,sizeof sample);
        __atomic_add_fetch(ok?frames+k:failed+k,1u,__ATOMIC_RELAXED);
    }
    IOSimpleLockLock(motionGate);
    if(epoch==state.epoch && same(c.id,source) && !c.replacing)c.delivered(ok,now);
    IOSimpleLockUnlock(motionGate);
}
void drive(void *,wait_result_t){
    for(;;){
        unsigned seen=__atomic_load_n(&ticket,__ATOMIC_ACQUIRE);
        if(motionPorts)for(unsigned k=0;k<2;k++)handle(k);
        if(magPortReady)handle(Mag);
        handleRgb();
        // Once enumeration and the one-sample probe finish, there is no
        // motion timer. The service tick handles bounded recovery.
        bool timed=false,rgbTimed=false;
        unsigned waitMs=250;
        IOSimpleLockLock(motionGate);
        if(state.online){
            rgbTimed=lampPort && lamps.waiting();
            if(rgbTimed && !hes::rgb::discovery(lamps.pending.op))waitMs=40;
            for(auto &c:state.ch)
                timed|=c.active || (c.pending==Op::Lookup && c.tries<5 && !display);
        }
        IOSimpleLockUnlock(motionGate);
        uint64_t deadline=0;
        timed|=rgbTimed;
        if(timed)clock_interval_to_deadline(waitMs,kMillisecondScale,&deadline);
        if(seen!=__atomic_load_n(&ticket,__ATOMIC_ACQUIRE))continue;
        wait_result_t w=timed ? assert_wait_deadline(event_t(&ticket),THREAD_UNINT,deadline) :
                              assert_wait(event_t(&ticket),THREAD_UNINT);
        if(w!=THREAD_WAITING)continue;
        if(seen!=__atomic_load_n(&ticket,__ATOMIC_ACQUIRE))
            (void)clear_wait(current_thread(),THREAD_AWAKENED);
        else (void)thread_block(THREAD_CONTINUE_NULL);
    }
}
}
extern "C" unsigned hes_motion_interval(unsigned k,unsigned value,bool set){
    if(k>=hes::motion::Count || !__atomic_load_n(&registered,__ATOMIC_ACQUIRE))return 0;
    IOSimpleLockLock(motionGate);
    const bool changed=set && state.ch[k].change(value);
    const unsigned requested=state.ch[k].requested;
    IOSimpleLockUnlock(motionGate);
    if(changed)wakeMotion();
    return requested;
}
extern "C" uint64_t hes_motion_counts(){
    const uint32_t a=__atomic_load_n(frames,__ATOMIC_RELAXED);
    const uint32_t g=__atomic_load_n(frames+1,__ATOMIC_RELAXED);
    return (uint64_t(g)<<32)|a;
}
extern "C" uint32_t hes_compass_count(){
    return __atomic_load_n(frames+Mag,__ATOMIC_RELAXED);
}
extern "C" bool hes_motion_test(){
    if(!__atomic_load_n(&registered,__ATOMIC_ACQUIRE) || !motionPorts ||
       __atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE))return false;
    static uint64_t nextTest;
    const uint64_t now=millis();
    IOSimpleLockLock(motionGate);
    const bool ok=state.online && now>=nextTest;
    if(ok){
        nextTest=now+6000;
        for(auto &c:state.ch)c.test(now);
    }
    IOSimpleLockUnlock(motionGate);
    if(ok)wakeMotion();
    return ok;
}
extern "C" void hes_motion_offline(){
    if(!__atomic_load_n(&registered,__ATOMIC_ACQUIRE))return;
    IOSimpleLockLock(motionGate);
    bool changed=state.link(state.node,state.port,state.instance,false);
    if(changed)lamps.link();
    IOSimpleLockUnlock(motionGate);
    if(changed)wakeMotion();
}
static void startMotionWorker(){
    unsigned off=0;
    if(!__atomic_compare_exchange_n(&driving,&off,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return;
    thread_t t=nullptr;
    if(kernel_thread_start(drive,nullptr,&t)==KERN_SUCCESS)thread_deallocate(t);
    else __atomic_store_n(&driving,0u,__ATOMIC_RELEASE);
}
extern "C" int hes_motion_attach(){
    if(__atomic_load_n(&registered,__ATOMIC_ACQUIRE))return 1;
    auto *table=sheng_qrtr_handle();
    if(!table)return 0;
    for(unsigned i=0;i<3 && !motionGate;i++)motionGate=IOSimpleLockAlloc();
    if(!motionGate)return 0;
    // One locator, three motion ports (accel/gyro/mag), three RGB clients and six TFTP listeners.
    static_assert(QCOM_QRTR_MAX_LOCAL>=13,"keep room for compass and sensor registry TFTP");
    motionPorts=hes::sensor::routes(*table,hes::motion::basePort,2,
        [](unsigned p){return !sheng_qrtr_register_port(0,0,p,receive,nullptr);});
    magPortReady=hes::sensor::routes(*table,hes::motion::magPort,1,
        [](unsigned p){return !sheng_qrtr_register_port(0,0,p,receive,nullptr);});
    lampPort=hes::sensor::routes(*table,hes::rgb::port,3,
        [](unsigned p){return !sheng_qrtr_register_port(0,0,p,recvRgb,nullptr);});
    lampRoutes=lampPort?7:0;
    if(!motionPorts && !magPortReady && !lampPort){
        IOSimpleLockFree(motionGate);motionGate=nullptr;
        hes_record("MARK DAILY SENSORPORT 0 0 0");
        return 0;
    }
    sheng_qrtr_set_service_hook(service,nullptr);
    __atomic_store_n(&registered,1u,__ATOMIC_RELEASE);
    startMotionWorker();
    return 1;
}
// The daily service thread already observes display state. No ALS policy.
extern "C" void hes_motion_tick(unsigned second){
    if(second<10 || second%30==2)(void)hes_rgb_register();
    if(!__atomic_load_n(&registered,__ATOMIC_ACQUIRE))return;
    if(!__atomic_load_n(&driving,__ATOMIC_ACQUIRE))startMotionWorker();
    const unsigned dark=__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE);
    const uint64_t now=millis();
    bool retry=false;
    ImuEvents events{};
    unsigned mask=0,rx[Count]{},errors=0;
    IOSimpleLockLock(motionGate);
    const bool changed=display!=dark;
    display=dark;
    if(state.online && !dark){
        if(motionPorts){retry|=state.ch[Accel].rearm(now,false,changed);retry|=state.ch[Gyro].rearm(now,false,changed);}
        if(magPortReady)retry|=state.ch[Mag].rearm(now,false,changed);
    }
    if(second%30==22)events=imu;
    if(second%30==20){
        mask=unsigned(state.online);
        for(unsigned k=0;k<hes::motion::Count;k++){
            const auto &c=state.ch[k];
            if(hes::motion::valid(c.id))mask|=2u<<k;
            if(c.active)mask|=8u<<k;
            rx[k]=c.received;
            if(k<2)errors+=c.errors;
        }
    }
    IOSimpleLockUnlock(motionGate);
    if(changed || retry)wakeMotion();
    tickRgb(second,dark!=0);
    const auto io=[](unsigned ix){return __atomic_load_n(hes_sensor_io+ix,__ATOMIC_RELAXED);};
    if(second%30==22){
        const auto counter=[](unsigned *p){return __atomic_load_n(p,__ATOMIC_RELAXED);};
        char row[128];
        snprintf(row,sizeof row,"MARK DAILY IMUEVENT %u %u %u %u %u %u %u %u",
            events.configs,events.empty,events.notices,events.faults,events.rejected,
            events.last,counter(&bad),counter(failed)+counter(failed+1));
        hes_record(row);
        if(counter(&bad) || events.stale || events.inactive){
            static_assert(unsigned(Reject::Count)==6,"update IMUDROP for new reject categories");
            snprintf(row,sizeof row,"MARK DAILY IMUDROP %u %u %u %u %u %u %u %u",
                counter(rejects),counter(rejects+1),counter(rejects+2),counter(rejects+3),
                counter(rejects+4),counter(rejects+5),events.stale,events.inactive);
            hes_record(row);
        }
    }
    if(second%30==23){
        char row[128];
        snprintf(row,sizeof row,"MARK DAILY SENSOPEN %u %u %u %u %u %u %u %u",
                 io(4),io(5),io(6),io(7),io(8),io(9),io(10),io(11));
        hes_record(row);
    }
    if(second%30==24){
        char row[128];
        snprintf(row,sizeof row,"MARK DAILY SENSORFS %u %u %u %u %u %u %u %u",
                 unsigned(native_fastrpc_stats[4]),unsigned(native_fastrpc_stats[5]),
                 unsigned(native_fastrpc_stats[6]),unsigned(native_fastrpc_stats[7]),
                 io(0),io(1),io(2),io(3));
        hes_record(row);
    }
    if(second%30!=20 && second%30!=21)return;
    char line[112];
    if(second%30==20){
        const auto counter=[](unsigned *p){return __atomic_load_n(p,__ATOMIC_RELAXED);};
        errors+=counter(&bad)+counter(failed)+counter(failed+1);
        snprintf(line,sizeof line,"MARK DAILY MOTION %u %u %u %u %u %u",mask,rx[0],rx[1],
            counter(frames),counter(frames+1),errors);
        hes_record(line);
        const unsigned magFound=unsigned((mask>>3)&1u);
        const unsigned magActive=unsigned((mask>>5)&1u);
        snprintf(line,sizeof line,"MARK DAILY COMPASS %u %u %u %u %u %u",
            unsigned(mask&1u),magFound,magActive,rx[Mag],counter(frames+Mag),counter(failed+Mag));
        hes_record(line);
        return;
    }else{
        snprintf(line,sizeof line,"MARK DAILY SENSORPD %d %d %d %d %d %d",
            native_fastrpc_stats[0],native_fastrpc_stats[1],native_fastrpc_stats[2],
            native_tftp_stats[0],native_tftp_stats[3],native_tftp_stats[4]);
    }
    hes_record(line);
}
extern "C" void hes_rgb_power_status(int code){
    int old=__atomic_exchange_n(&rgbPower,code,__ATOMIC_ACQ_REL);
    if(code<=0 || old>0 || !__atomic_load_n(&registered,__ATOMIC_ACQUIRE) || !lampPort)return;
    IOSimpleLockLock(motionGate);
    const bool wake=state.online && !lamps.disabled && !hes::motion::valid(lamps.id) && !lamps.pending.txn;
    if(wake){lamps.attempts=0;lamps.due=0;}
    IOSimpleLockUnlock(motionGate);
    if(wake)wakeMotion();
}
extern "C" void hes_rgb_blank(){
    __atomic_store_n(&rgbBlank,1u,__ATOMIC_RELEASE);
    if(__atomic_load_n(&registered,__ATOMIC_ACQUIRE) && lampPort)wakeMotion();
}
extern "C" int hes_rgb_request(const HesRgbRequest *r){
    if(!hes_rgb_valid(r) || !__atomic_load_n(&registered,__ATOMIC_ACQUIRE) || !lampPort)return 0;
    IOSimpleLockLock(motionGate);
    const bool powerOK=r->mode==HesRgbOff || __atomic_load_n(&rgbPower,__ATOMIC_ACQUIRE)>0;
    const bool ok=powerOK && state.online && lamps.request(*r,__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)!=0);
    IOSimpleLockUnlock(motionGate);
    if(ok)wakeMotion();
    return ok;
}
// The thermal worker is the only producer. Publishing a readout does
// not require a lamp SUID, sensor registration or GPIO operations.
static HesFanReadout recentFan{};
static unsigned fanSeq;
extern "C" void hes_rgb_fan(const HesFanReadout *value){
    if(!value)return;
    const unsigned seq=__atomic_load_n(&fanSeq,__ATOMIC_RELAXED);
    __atomic_store_n(&fanSeq,seq+1u,__ATOMIC_RELEASE);
    recentFan=*value;
    __atomic_store_n(&fanSeq,seq+2u,__ATOMIC_RELEASE);
}
static HesFanReadout readRecentFan(){
    HesFanReadout snap{};
    for(unsigned tries=0;tries<16;++tries){
        const unsigned a=__atomic_load_n(&fanSeq,__ATOMIC_ACQUIRE);
        if(a&1u)continue;
        snap=recentFan;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if(__atomic_load_n(&fanSeq,__ATOMIC_RELAXED)==a)return snap;
    }
    return snap;
}
extern "C" void hes_rgb_get(HesRgbInfo *out){
    if(!out)return;
    *out={};
    out->power=__atomic_load_n(&rgbPower,__ATOMIC_ACQUIRE);
    out->fan=readRecentFan();
    if(!__atomic_load_n(&registered,__ATOMIC_ACQUIRE))return;
    const uint64_t now=millis();
    IOSimpleLockLock(motionGate);
    const bool retry=lampPort && state.online && lamps.retry(now);
    *out=lamps.status(state.online,__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)!=0,out->power);
    out->routes=lampRoutes;
    out->fan=readRecentFan();
    out->responses=lampResponses;
    out->malformed=__atomic_load_n(&lampMalformed,__ATOMIC_RELAXED);
    out->configReads=__atomic_load_n(hes_sensor_io+2,__ATOMIC_RELAXED);
    out->registryReads=__atomic_load_n(hes_sensor_io+1,__ATOMIC_RELAXED);
    out->emptyLookups=blankLookups;
    out->lookupErrors=lookupFaults;
    out->rpcStage=native_fastrpc_stats[0];
    out->rpcResult=native_fastrpc_stats[1];
    out->tftpStage=native_tftp_stats[0];
    IOSimpleLockUnlock(motionGate);
    if(retry)wakeMotion();
}
