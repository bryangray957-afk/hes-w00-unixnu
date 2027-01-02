// HES-W00. All blocking bring-up runs off the display workloop. No writes
// to Android volumes. No probe may touch a DMA arena the loader did not own.
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <sys/errno.h>
#include <IOKit/IOLocks.h>
#include "HesDma.h"
#include "HesSystemPower.inc"
#include "HesSmmuGuard.h"
#include "HesRsc.inc"
#include "../package/HesTouchStage.h"
static IOLock *streamLock;
extern "C" void hes_smmu_acquire(){IOLockLock(streamLock);}
extern "C" void hes_smmu_release(){IOLockUnlock(streamLock);}

extern "C" {
void hes_record(const char *);
extern unsigned hes_irq_slow,hes_irq_handlers,hes_preempt_slow,hes_preempt_first[12];
extern uint64_t hes_irq_peak;
int sheng_fw_open(const char *,void **,uint64_t *);
void sheng_fw_close(void *);
bool iceland_adsp_start(unsigned);
void iceland_wifi_probe();
unsigned hes_bt_announce();
bool iceland_bluetooth_probe();
void qbt_transport_boot_result(int,const char *,uint32_t);
bool hes_audio_register();
void hes_audio_start();
void hes_battery_start();
#ifdef HES_VIDEO
extern volatile int32_t native_video_stats[24];
extern volatile uint32_t vt_paravirt_stage,vt_paravirt_opens,vt_paravirt_messages,vt_paravirt_refused;
extern volatile uint32_t iris_media_stats[14],native_video_fw_errors;
extern uint32_t hes_iris_recovery[8];
extern volatile uint32_t vt_host_frames_in,vt_host_frames_out,vt_host_frames_dropped;
extern volatile uint32_t vt_host_errors,vt_host_error_stage;
extern volatile int32_t vt_host_error_value;
#endif
#ifdef HES_DFPS
void hes_dfps_snapshot(unsigned *);
#endif
#ifdef HES_CHASSIS
int hes_light_power();
void hes_rgb_power_status(int);
void hes_fan_tick(unsigned);
void hes_connector_tick();
#endif
#ifdef HES_IMU
void hes_motion_tick(unsigned);
void hes_haptic_tick(unsigned);
#endif
bool hes_backlight_start();
void hes_backlight_refresh();
extern volatile int32_t native_adsp_stats[16],native_audio_service[8];
extern volatile uint32_t native_wifi_stats[29],native_bt_stats[16];
extern volatile int32_t native_audio_stats[16];
extern unsigned hes_wifi_session,hes_join_state;
extern uint32_t hes_bt_live[7],hes_bt_frame_stats[6],hes_bt_health[55],hes_bt_recovery[6],hes_bt_board[3];
extern volatile uint32_t qbt_transport_activity[4];
extern uint32_t hes_bt_tty_stats[7],hes_bt_services[3];
#ifdef HES_BT_HW_PROFILE
// The release check requires the profile list to contain only bluetoothd.
// Reads by unrelated services, including corebrightnessd, do not count.
extern volatile uint32_t native_vmm_hide_hits;
#endif
extern volatile int native_owner_app_cryptex_stage,native_owner_app_cryptex_status,native_owner_addon_sbin_status;

}
namespace {
unsigned started,logs;
void note(const char *phase,int a,int b,int c){
    char message[96];
    snprintf(message,sizeof message,"MARK DAILY %s %d %d %d",phase,a,b,c);
    hes_record(message);
}
// Report presence, publication and agreement without formatting an identifier.
static void unitSnapshot(){
    auto *expert=IOService::getPlatform();
    auto *root=expert?expert->getProvider():nullptr;
    if(!root){note("UNIT",0,0,0);return;}
    auto *unit=OSDynamicCast(OSData,root->getProperty("hes-unit-serial"));
    auto *published=OSDynamicCast(OSString,root->getProperty("IOPlatformSerialNumber"));
    const bool paired=unit && unit->getLength()==17;
    const bool visible=published && published->getLength()==16;
    const bool agree=paired && visible &&
        !memcmp(unit->getBytesNoCopy(),published->getCStringNoCopy(),17);
    note("UNIT",paired,visible,agree);
}
// Available even when enumeration on the other computer never completed.
// These numbers describe handoff to the OS, not the state of its UI switch.
void btSnapshot(unsigned sec){
    if(sec%3 && sec%30!=25 && sec%30!=26 && sec%30!=28)return;
    const auto count=[](const uint32_t *v){return __atomic_load_n(v,__ATOMIC_ACQUIRE);};
    char boot[152],hci[112],scan[120],addr[124],delivery[112],classic[152];
    snprintf(boot,sizeof boot,"%d %u %u %u %u %u %u %u %u %u %u %u %u %u %u",
        int(native_bt_stats[0]),native_bt_stats[1],native_bt_stats[3],native_bt_stats[14],native_bt_stats[15],
        count(hes_bt_services),count(hes_bt_services+1),count(hes_bt_services+2),
        count(hes_bt_tty_stats),count(hes_bt_tty_stats+1),count(hes_bt_tty_stats+2),count(hes_bt_tty_stats+3),
        count(hes_bt_tty_stats+4),count(hes_bt_live)&1u,count(hes_bt_live+5));
    const auto f=[&](unsigned i){return count(hes_bt_health+i);};
    snprintf(hci,sizeof hci,"MARK DAILY BTHCI %u %u %u %u %u %u %u %u",
        f(0),f(1),f(2),f(3),f(4),f(5),f(6),f(7));
    snprintf(scan,sizeof scan,"MARK DAILY BTSCAN %u %u %u %u %u %u %u %u %u",
        f(8),f(9),f(10),f(11),f(12),f(13),f(14),f(15),f(16));
    snprintf(addr,sizeof addr,"MARK DAILY BTADDR %u %u %u %u %u %u %u %u %u",
        f(17),f(18),f(19),f(20),f(21),f(22),f(23),f(24),f(25));
    snprintf(delivery,sizeof delivery,"MARK DAILY BTDELIVERY %u %u %u %u %u %u %u",
        f(26),f(27),f(28),f(29),count(hes_bt_frame_stats+1),
        count(hes_bt_frame_stats+2),count(hes_bt_tty_stats+5));
    // Keep BR/EDR and LE separate. A cancelled inquiry, an inquiry with
    // no results and a failed name lookup are distinct failure points.
    const unsigned query=f(8),results=f(15),done=f(28),cancel=f(29);
    snprintf(classic,sizeof classic,"MARK DAILY BTCLASSIC %u %u %u %u %u %u %u %u %u %u %u %u %u",
        query,done,cancel,results,f(30),f(31),f(32),f(33),f(34),f(35),f(36),f(37),f(38));
    char hid[128];
    const auto brInputs=f(39),leInputs=f(40),scanKind=f(45);
    snprintf(hid,sizeof hid,"MARK DAILY BTHID %u %u %u %u %u %u %u %u %u %u",
        brInputs,leInputs,f(41),f(42),f(43),f(44),scanKind,f(46),f(47),f(48));
    static unsigned prevBr,prevLe,prevScan,prevInterval,prevWindow;
    if(sec%30==18 || prevBr!=brInputs || prevLe!=leInputs || prevScan!=scanKind ||
       prevInterval!=f(46) || prevWindow!=f(47)){
        hes_record(hid);
        prevBr=brInputs;prevLe=leInputs;prevScan=scanKind;
        prevInterval=f(46);prevWindow=f(47);
    }
    static unsigned previousFocus[6];
    bool changed=false;
    for(unsigned i=0;i<6;++i){
        const unsigned v=f(49+i);
        changed|=previousFocus[i]!=v;
        previousFocus[i]=v;
    }
    const auto *v=previousFocus;
    char focus[96];
    snprintf(focus,sizeof focus,"MARK DAILY BTFOCUS %u %u %u %u %u %u",
             v[0],v[1],v[2],v[3],v[4],v[5]);
    // Must coincide with the 3 s snapshot cadence. Periodically resend
    // even the idle values so a dropped first change isn't ambiguous.
    if(changed || sec%30==15)hes_record(focus);
    char recovery[104];
    snprintf(recovery,sizeof recovery,"MARK DAILY BTRECOVER %u %u %u %u %u %u",
        count(hes_bt_recovery),count(hes_bt_recovery+1),count(hes_bt_recovery+2),
        count(hes_bt_recovery+3),count(hes_bt_recovery+4),count(hes_bt_recovery+5));
    static unsigned previousState=~0u,previousAttempt,previousQuery,previousResults,previousDone,previousCancel;
    const auto state=count(hes_bt_recovery),attempts=count(hes_bt_recovery+1);
    if(sec%30==21 || previousState!=state || previousAttempt!=attempts){
        hes_record(recovery);
        previousState=state;previousAttempt=attempts;
    }
    if(sec%30==24 || previousQuery!=query || previousResults!=results ||
       previousDone!=done || previousCancel!=cancel){
        hes_record(classic);
        previousQuery=query;previousResults=results;previousDone=done;previousCancel=cancel;
    }
    if(sec%30==27)hes_record(delivery);
    if(sec%30==28)hes_record(addr);
    if(sec%30==25)hes_record(hci);
    if(sec%30==26)hes_record(scan);
    if(auto *root=IOService::getPlatform()){
        auto publish=[&](const char *key,const char *value){
            auto *prior=root->copyProperty(key);
            auto *s=OSDynamicCast(OSString,prior);
            if(!s || !s->isEqualTo(value))root->setProperty(key,value);
            if(prior)prior->release();
        };
#ifdef HES_BT_HW_PROFILE
        char profile[32];
        const unsigned reads=__atomic_load_n(&native_vmm_hide_hits,__ATOMIC_RELAXED);
        snprintf(profile,sizeof profile,"%u",reads);
        publish("HESBtHw",profile);
        if(sec%30==25)note("BTHW",int(reads),0,0);
#endif
        publish("HESBtBoot",boot);
        publish("HESBtHci",hci+sizeof("MARK DAILY BTHCI ")-1);
        publish("HESBtScan",scan+sizeof("MARK DAILY BTSCAN ")-1);
        publish("HESBtAddress",addr+sizeof("MARK DAILY BTADDR ")-1);
        publish("HESBtDelivery",delivery+sizeof("MARK DAILY BTDELIVERY ")-1);
        publish("HESBtClassic",classic+sizeof("MARK DAILY BTCLASSIC ")-1);
        publish("HESBtInput",hid+sizeof("MARK DAILY BTHID ")-1);
        publish("HESBtFocus",focus+sizeof("MARK DAILY BTFOCUS ")-1);
        publish("HESBtRecovery",recovery+sizeof("MARK DAILY BTRECOVER ")-1);
        char board[60];
        snprintf(board,sizeof board,"%u %u %u",count(hes_bt_board),count(hes_bt_board+1),count(hes_bt_board+2));
        publish("HESBtBoard",board);
        if(sec%30==27)note("BTBOARD",count(hes_bt_board),count(hes_bt_board+1),count(hes_bt_board+2));
#ifdef HES_DFPS
        unsigned rates[6]{};
        hes_dfps_snapshot(rates);
        char rate[100];
        snprintf(rate,sizeof rate,"MARK DAILY PANELRATE %u %u %u %u %u %u",
            rates[0],rates[1],rates[2],rates[3],rates[4],rates[5]);
        publish("HESPanelRate",rate+sizeof("MARK DAILY PANELRATE ")-1);
        if(sec%30==9)hes_record(rate);
#endif
#ifdef HES_VIDEO
        char flow[196];
        // All processes together. Never log video bytes, URLs or player IDs.
        snprintf(flow,sizeof flow,"MARK DAILY VTFLOW %u %u %u %u %u %u %u %d %u %u %u %u %u %u",
                 vt_host_frames_in,iris_media_stats[9],iris_media_stats[11],vt_host_frames_out,
                 vt_host_frames_dropped,vt_host_errors,vt_host_error_stage,vt_host_error_value,
                 iris_media_stats[12],iris_media_stats[4],iris_media_stats[5],native_video_fw_errors,
                 iris_media_stats[13],vt_paravirt_stage);
        publish("HESVideoFlow",flow+sizeof("MARK DAILY VTFLOW ")-1);
        const auto vr=[](unsigned i){return __atomic_load_n(hes_iris_recovery+i,__ATOMIC_ACQUIRE);};
        const unsigned failures=vr(0);
        static unsigned lastFailures,lastGood;
        if(failures && (sec%15==0 || failures!=lastFailures || vr(3)!=lastGood)){
            lastFailures=failures;lastGood=vr(3);
            char recover[128];
            snprintf(recover,sizeof recover,"MARK DAILY VTRECOVER %u %u %u %u %u %u %u %u",
                     failures,vr(1),vr(2),lastGood,vr(4),vr(5),vr(6),vr(7));
            publish("HESVideoRecovery",recover+sizeof("MARK DAILY VTRECOVER ")-1);
            hes_record(recover);
        }
        static unsigned lastIn,lastOut,lastErr;
        if(sec%30==12 || lastIn!=vt_host_frames_in || lastOut!=vt_host_frames_out || lastErr!=vt_host_errors){
            hes_record(flow);
            lastIn=vt_host_frames_in;lastOut=vt_host_frames_out;lastErr=vt_host_errors;
        }
#endif
    }
}
// Re-emit snapshots out of phase with each other. The initial USB burst
// can precede enumeration or overrun the small non-blocking event queue.
void snapshot(unsigned second){
    btSnapshot(second);
    if(second==0 || second==18 || second%120==56)unitSnapshot();
    // F6 and F8 keep the unslid call sites. Report only durations and
    // counts here, outside the interrupt path, on the existing service tick.
    if(second%5==1){
        const auto n=[](unsigned *v){return __atomic_load_n(v,__ATOMIC_ACQUIRE);};
        const unsigned irq=n(&hes_irq_slow),pre=n(&hes_preempt_slow);
        static unsigned oldIrq,oldPre;
        if(second%30==1 || oldIrq!=irq || oldPre!=pre){
            char row[112];
            const auto peak=__atomic_load_n(&hes_irq_peak,__ATOMIC_ACQUIRE);
            snprintf(row,sizeof row,"MARK DAILY KGUARD %u %u %u %u %u %u",irq,n(&hes_irq_handlers),
                unsigned(peak>>32),pre,n(hes_preempt_first),n(hes_preempt_first+6));
            hes_record(row);
            oldIrq=irq;oldPre=pre;
        }
    }
#ifdef HES_VIDEO
    if(second%5==2){
        char line[152];
        snprintf(line,sizeof line,"MARK DAILY VIDEO %d %d %d %u %u %u %u %u %u %u %u %u %d %d",
                 native_video_stats[0],native_video_stats[1],native_video_stats[15],
                 vt_paravirt_stage,vt_paravirt_opens,vt_paravirt_messages,vt_paravirt_refused,
                 iris_media_stats[0],iris_media_stats[1],iris_media_stats[11],iris_media_stats[12],
                 native_video_fw_errors,native_video_stats[10],native_video_stats[11]);
        hes_record(line);
    }
#endif
#ifdef HES_IMU
    hes_motion_tick(second);
    hes_haptic_tick(second);
#endif
#ifdef HES_CHASSIS
    hes_connector_tick();
    hes_fan_tick(second);
#endif
    switch(second%30){
    case 0:note("WIFI",int(native_wifi_stats[0]),__atomic_load_n(&hes_wifi_session,__ATOMIC_ACQUIRE),
                __atomic_load_n(&hes_join_state,__ATOMIC_ACQUIRE));break;
    case 5:note("PSCI",hesPsciVersion,__atomic_load_n(&hesPsciCaps,__ATOMIC_ACQUIRE),hesPowerOwner());break;
    case 6:note("AUDIO",native_audio_stats[0],native_audio_service[0],native_audio_stats[5]);break;
    case 7:if(native_audio_stats[0]==-16)note("AMP",-16,native_audio_stats[5],native_audio_stats[6]);break;
    case 8:note("BTSTEP",int(native_bt_stats[0]),int(native_bt_stats[1]),int(native_bt_stats[3]));break;
    case 9:note("BTTLV",native_bt_stats[13],native_bt_stats[8],native_bt_stats[9]);break;
    case 10:note("BTACK",native_bt_stats[10],native_bt_stats[11],native_bt_stats[12]);break;
    case 11:
        note("BTSVC",int(__atomic_load_n(hes_bt_services,__ATOMIC_ACQUIRE)),
             int(__atomic_load_n(hes_bt_services+1,__ATOMIC_RELAXED)),
             int(__atomic_load_n(hes_bt_services+2,__ATOMIC_RELAXED)));
        break;
    case 12:note("BTID",native_bt_stats[14],native_bt_stats[15],native_bt_stats[3]);break;
    case 24:{
        char line[104];
        const auto count=[](unsigned i){return __atomic_load_n(hes_bt_frame_stats+i,__ATOMIC_RELAXED);};
        snprintf(line,sizeof line,"MARK DAILY BTRX %u %u %u %u %u %u",
                 count(0),count(1),count(2),count(3),count(4),count(5));
        hes_record(line);
        break;
    }
    case 19:{
        char line[112];
        const auto value=[](unsigned i){return __atomic_load_n(hes_bt_tty_stats+i,__ATOMIC_ACQUIRE);};
        snprintf(line,sizeof line,"MARK DAILY BTTTY %u %u %u %u %u %u %u",
                 value(0),value(1),value(2),value(3),value(4),value(5),value(6));
        hes_record(line);
        break;
    }
    case 18:
        if(second<180){
            note("APPS",native_owner_app_cryptex_stage,native_owner_app_cryptex_status,
                 native_owner_addon_sbin_status);
        }
        break;
    case 17:{
        char line[96];
        const auto count=[](unsigned n){return __atomic_load_n(&qbt_transport_activity[n],__ATOMIC_RELAXED);};
        snprintf(line,sizeof line,"MARK DAILY BTCLIENT %u %u %u %u",count(0),count(1),count(2),count(3));
        hes_record(line);
        break;
    }
    case 13:if(native_audio_stats[8] || native_audio_stats[7])
                note("AMPPIN",native_audio_stats[7],native_audio_stats[8],native_audio_stats[9]);
            break;
    case 14:case 15:case 16:{
        const auto bt=[](unsigned i){return int(__atomic_load_n(&hes_bt_live[i],__ATOMIC_RELAXED));};
        if(second%30==14)note("BTIO",bt(0),bt(1),bt(2));
        if(second%30==15)note("BTFIFO",bt(3),bt(4),bt(5));
        if(second%30==16)note("BTIRQ",bt(6),native_bt_stats[1],native_bt_stats[12]);
        break;
    }
    }
}
bool allowed(IORegistryEntry *chosen,hes::Range arena){
    if(!chosen)return false;
    auto *kept=OSDynamicCast(OSData,chosen->getProperty("darwinboot-memory-outside-kept"));
    auto *freeList=OSDynamicCast(OSData,chosen->getProperty("darwinboot-memory-outside"));
    return kept && freeList &&
        hes::covered(arena,kept->getBytesNoCopy(),kept->getLength()) &&
        hes::separate(arena,freeList->getBytesNoCopy(),freeList->getLength());
}
bool available(const char *path){
    void *file=nullptr;
    uint64_t length=0;
    if(sheng_fw_open(path,&file,&length)!=0 || !file)return false;
    sheng_fw_close(file);
    return length!=0;
}
bool audioFiles(){
    return available("/private/var/firmware/audio/adsp.mbn") &&
           available("/private/var/firmware/audio/adsp_dtb.mbn");
}
unsigned firmware(){
    // These come from the guest's APFS seed, independently of the GPU addon.
    // Inspect just vnode attributes, without reading a second copy into RAM.
    unsigned ready=0;
    for(unsigned i=0;i<6;i++){
        if(!(ready&1) && audioFiles())ready|=1;
        if(!(ready&2) && available("/private/var/firmware/kiwi/amss20.bin") &&
           available("/private/var/firmware/kiwi/phy_ucode20.elf") &&
           available("/private/var/firmware/kiwi/hes_w00_bdwlan.elf") &&
           available("/private/var/firmware/kiwi/hes_regdb.bin"))ready|=2;
        if(!(ready&4) && available("/private/var/firmware/bt/hmtbtfw20.tlv") &&
           available("/private/var/firmware/bt/hmtnv20.b2e"))ready|=4;
        if(ready==7)break;
        IOSleep(1000);
    }
    return ready;
}
// Data can arrive after the initial six checks. This one service thread
// owns registration. Never republish the tty or spawn a second UART owner.
static bool startBluetooth(unsigned sec,unsigned &front,bool haveFiles){
    static bool reported=false;
    if(sec>30 && sec%15)return false;
    if(!front)front=hes_bt_announce();
    if(!front)return false;
    if(haveFiles || (available("/private/var/firmware/bt/hmtbtfw20.tlv") &&
                     available("/private/var/firmware/bt/hmtnv20.b2e")))
        return iceland_bluetooth_probe();
    if(!reported && sec>=30){
        reported=true;
        native_bt_stats[1]=11;
        native_bt_stats[0]=0xffffffffu;
        qbt_transport_boot_result(ENOENT,"hamilton",0);
    }
    return false;
}
void waitTouch(){
    // Goodix takes the first active TCS0 votes. Do not let WLAN/BT vote
    // while it is setting up SE2. This runs only on the service worker.
    unsigned readingMs=0,last=0;
    for(;;){
        unsigned stage=__atomic_load_n(&hes_touch_stage,__ATOMIC_ACQUIRE);
        if(stage!=last){note("TOUCH",stage,readingMs,0);last=stage;}
        if(hes::touchReleasedRails(stage,readingMs))return;
        hes_backlight_refresh();
        IOSleep(100);
        if(stage==unsigned(TouchStage::Reading))readingMs+=100;
    }
}
void run(void *,wait_result_t){
    hesInstallPower();
    // Register the TTY while the other services are starting. The TTY
    // blocks opens until the UART owner signals boot success or failure.
    unsigned front=hes_bt_announce();
    note("BTFRONT",front,0,0);
    if(!hes_backlight_start())note("PANEL",-1,0,0);
    hes_battery_start();
    streamLock=IOLockAlloc();
    if(!streamLock)note("LOCK",-1,0,0);
    auto *chosen=IORegistryEntry::fromPath("/chosen",gIODTPlane);
    const bool audioAllowed=streamLock && allowed(chosen,hes::audioSensors);
    bool wifi=streamLock && allowed(chosen,hes::wlan);
    if(chosen)chosen->release();
    note("RAM",audioAllowed,wifi,0);
    waitTouch();
    const unsigned fw=firmware();
    bool audio=audioAllowed && (fw&1);
    wifi=wifi && (fw&2);
    note("FW",fw,audio,wifi);
    // Keep the ADSP locator available even when the audio graph cannot start.
    bool speaker=audio && hes_audio_register();
#ifdef HES_CHASSIS
    // Lamp and fan power live on PMIC GPIO11 pins reached over SPMI. They
    // do not depend on the audio graph, so report them on every start.
    {
        const int pin=hes_light_power();
        hes_rgb_power_status(pin);
        note("RGBPOWER",pin,0,0);
    }
#endif
    // The sensor PD and audio share the ADSP DMA arena. Failure to
    // publish a speaker is independent; a missing reservation is not.
    if(audio)audio=iceland_adsp_start(2);
    auto lateAdsp=[&](unsigned second){
        if(audio || !audioAllowed || (second>30 && second%15) || !audioFiles())return;
        if(!speaker)speaker=hes_audio_register();
        audio=iceland_adsp_start(2);
        note("FW",fw|1,audio,wifi);
    };
    if(!wifi)native_wifi_stats[0]=0xffffffffu;
    // Defer hardware power changes until Goodix releases shared TCS0.
    bool btLaunched=startBluetooth(0,front,fw&4);
    int oldDsp=-99,oldRadio=-99,oldBt=-99;
    bool radio=false;
    // Only one shared-rail transition at a time. A missing DSP must not
    // hold the radios or physical keys hostage.
    for(unsigned i=0;i<480;i++){
        hes_backlight_refresh();
        int dsp=native_adsp_stats[0], nw=static_cast<int32_t>(native_wifi_stats[0]);
        int btState=static_cast<int32_t>(native_bt_stats[0]);
        const bool dspChanged=oldDsp!=dsp;
        if(dspChanged){oldDsp=dsp;note("DSP",dsp,native_adsp_stats[1],native_adsp_stats[3]);}
        if(oldRadio!=nw){oldRadio=nw;note("WLAN",nw,native_wifi_stats[1],native_wifi_stats[2]);}
        if(oldBt!=btState){oldBt=btState;note("BT",btState,native_bt_stats[1],native_bt_stats[4]);}
        if(i && i%5==0)lateAdsp(i/5);
        if(audio && !speaker && i && i%25==0)speaker=hes_audio_register();
        if(speaker && dsp>=12 && (dspChanged || i%25==0))hes_audio_start();
        // ADSP uses TCS1, WLAN/BT TCS0. StRails has initialized the
        // shared RSC interrupt mask. Bound the wait for an absent DSP.
        if(wifi && !radio && (!audio || dsp<0 || dsp>=7 || i>=15)){
            radio=true;
            iceland_wifi_probe();
        }
        if(i && i%5==0 && !btLaunched)btLaunched=startBluetooth(i/5,front,false);
        if(i%5==0)snapshot(i/5);
        if(i==240 || i==479)note("HAL",native_audio_service[0],0,0);
        if(i==479)note("LINK",nw,btState,logs);
        IOSleep(200);
    }
    for(unsigned sec=96;;sec++){
        hes_backlight_refresh();
        lateAdsp(sec);
        if(audio && sec%5==1){
            if(!speaker)speaker=hes_audio_register();
            if(speaker && native_adsp_stats[0]>=12)hes_audio_start();
        }
        if(!btLaunched)btLaunched=startBluetooth(sec,front,false);
        snapshot(sec);IOSleep(1000);
    }
}
}
// Count reference diagnostics without forwarding arbitrary format strings.
// They may contain scan names, packet contents or Bluetooth identities.
extern "C" void iceland_power_log(const char *,...){__atomic_add_fetch(&logs,1u,__ATOMIC_RELAXED);}
extern "C" void hes_daily_start(){
    if(__atomic_exchange_n(&started,1u,__ATOMIC_ACQ_REL))return;
    thread_t t=nullptr;
    kern_return_t kr=kernel_thread_start(run,nullptr,&t);
    if(kr==KERN_SUCCESS)thread_deallocate(t);
    else {note("THREAD",kr,0,0); __atomic_store_n(&started,0u,__ATOMIC_RELEASE);}
}
