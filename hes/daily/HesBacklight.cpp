// SPDX-License-Identifier: BSD-2-Clause-Patent
// IODisplayParameters as in IcelandBacklight, using HES's existing DSI
// workloop. No foreign board I2C backlight, interrupts or PWM writes.
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOPlatformExpert.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSDictionary.h>
#include <kern/task.h>
#include <mach/kmod.h>
#include "HesPanel.h"
extern "C" void hes_bt_foreground(bool);
#ifdef HES_MOTION_HID
extern "C" uint64_t hes_motion_counts();
extern "C" uint32_t hes_compass_count();
extern "C" bool hes_motion_test();
#endif
#ifdef HES_DFPS
#include "HesRefresh.h"
extern "C" uint64_t hes_dfps_status();
extern "C" bool hes_dfps_request(uint64_t,bool);
#endif
#include "../usb/HesConnectorInfo.h"
#include "../package/HesBrightness.h"
#include <libkern/c++/OSData.h>
extern "C" {
extern kmod_info_t g_kernel_kmod_info;
void hes_light_static_init() __asm__("__GLOBAL__sub_I_HesBacklight.cpp");
void hes_record(const char *);
unsigned hes_panel_status,hes_panel_request,hes_panel_position=2560;
extern unsigned hes_wifi_session,hes_join_state,hes_net_rate[5];
extern unsigned hes_touch_stage,hes_touch_reason,hes_diag_touch[5];
unsigned hes_usb_state();
unsigned hes_usb_clock_snapshot[6];
unsigned hes_goodix_frames();
extern volatile int32_t native_audio_stats[16];
extern volatile uint32_t native_wifi_stats[29],native_bt_stats[16];
}
// Only the role worker writes. The periodic publisher never reads
// controller MMIO, even with no cable attached after a terminal fault.
static HesUsbStop usbStopped{};
static unsigned usbStopReady;
extern "C" void hes_usb_failed(const HesUsbStop *stop){
    if(!stop || __atomic_load_n(&usbStopReady,__ATOMIC_ACQUIRE))return;
    usbStopped=*stop;
    __atomic_store_n(&usbStopReady,1u,__ATOMIC_RELEASE);
}
#include "HesSystemLight.inc"
class HesBacklight : public IOService {
    OSDeclareDefaultStructors(HesBacklight)
    unsigned last=~0u,lastWifi=~0u,lastSession=~0u,lastBT=~0u,lastSound=~0u;
    unsigned lastJoin=~0u,lastPaired=~0u,lastUp=~0u;
    unsigned lastStage=~0u,lastReason=~0u,lastFrames=~0u,lastEvents=~0u,lastUSB=~0u;
    unsigned lastRate[5]={};
    bool clocksPublished=false,usbStopPublished=false;
#ifdef HES_DFPS
    uint64_t lastRefresh=~0ull;
#endif
#ifdef HES_MOTION_HID
    uint64_t lastMotion=~0ull;
    unsigned lastCompass=~0u;
#endif
    void metric(const char *key,unsigned v,unsigned &old){
        if(v!=old || !getProperty(key)){
            setProperty(key,(unsigned long long)v,32);
            old=v;
        }
    }
    void params(unsigned level){
        auto *d=OSDictionary::withCapacity(1);
        auto *b=OSDictionary::withCapacity(3);
        auto *lo=OSNumber::withNumber(0ULL,32);
        auto *hi=OSNumber::withNumber(HesMaxLevel,32);
        auto *cur=OSNumber::withNumber(level,32);
        if(lo && hi && cur && b && d){
            b->setObject("min",lo); b->setObject("max",hi); b->setObject("value",cur);
            d->setObject("brightness",b);
            setProperty("IODisplayParameters",d);
        }
        OSSafeReleaseNULL(cur); OSSafeReleaseNULL(lo); OSSafeReleaseNULL(hi);
        OSSafeReleaseNULL(b); OSSafeReleaseNULL(d);
    }
public:
    void refresh(){
        unsigned s=__atomic_load_n(&hes_panel_status,__ATOMIC_ACQUIRE);
        if((s^last)&HesLevelMask)params(s&HesLevelMask);
        refreshNative(s);
        metric("HESDisplay",s,last);
#ifdef HES_MOTION_HID
        const uint64_t motion=hes_motion_counts();
        if(motion!=lastMotion && setProperty("HESMotionCounts",(unsigned long long)motion,64))
            lastMotion=motion;
        metric("HESCompassCount",hes_compass_count(),lastCompass);
#endif
#ifdef HES_DFPS
        const uint64_t selection=hes_dfps_status();
        if(selection!=lastRefresh && setProperty(HES_REFRESH_STATUS,(unsigned long long)selection,64))
            lastRefresh=selection;
#endif
        metric("HESWLAN",native_wifi_stats[0],lastWifi);
        metric("HESWiFiSession",__atomic_load_n(&hes_wifi_session,__ATOMIC_ACQUIRE),lastSession);
        metric("HESAutoJoin",__atomic_load_n(&hes_join_state,__ATOMIC_ACQUIRE),lastJoin);
        const char *keys[]={"HESRxKbps","HESTxKbps","HESMHz","HESRSSI","HESPhyTx100K"};
        for(unsigned i=0;i<5;i++)
            metric(keys[i],__atomic_load_n(&hes_net_rate[i],__ATOMIC_ACQUIRE),lastRate[i]);
        metric("HESBluetooth",native_bt_stats[0],lastBT);
        metric("HESAudio",native_audio_stats[0],lastSound);
        metric("HESGoodixStage",__atomic_load_n(&hes_touch_stage,__ATOMIC_ACQUIRE),lastStage);
        metric("HESGoodixReason",__atomic_load_n(&hes_touch_reason,__ATOMIC_ACQUIRE),lastReason);
        metric("HESGoodixFrames",hes_goodix_frames(),lastFrames);
        metric("HESInputDown",__atomic_load_n(&hes_diag_touch[2],__ATOMIC_RELAXED),lastEvents);
        metric("HESInputPaired",__atomic_load_n(&hes_diag_touch[1],__ATOMIC_RELAXED),lastPaired);
        metric("HESInputUp",__atomic_load_n(&hes_diag_touch[3],__ATOMIC_RELAXED),lastUp);
        metric("HESUSBResult",hes_usb_state(),lastUSB);
        if(!usbStopPublished && __atomic_load_n(&usbStopReady,__ATOMIC_ACQUIRE))
            usbStopPublished=setProperty(HES_USB_STOP_PROPERTY,(void *)&usbStopped,sizeof usbStopped);
        if(!clocksPublished && __atomic_load_n(hes_usb_clock_snapshot+5,__ATOMIC_ACQUIRE))
            clocksPublished=setProperty("HESUSBClocks",static_cast<void *>(hes_usb_clock_snapshot),5*sizeof(uint32_t));
    }
    IOReturn setProperties(OSObject *obj) override {
        auto *dict=OSDynamicCast(OSDictionary,obj);
        if(!dict)return kIOReturnBadArgument;
        if(IOUserClient::clientHasPrivilege(current_task(),kIOClientPrivilegeLocalUser)!=kIOReturnSuccess &&
           IOUserClient::clientHasPrivilege(current_task(),kIOClientPrivilegeAdministrator)!=kIOReturnSuccess)
            return kIOReturnNotPrivileged;
        unsigned s=__atomic_load_n(&hes_panel_status,__ATOMIC_ACQUIRE);
        if(auto *hint=dict->getObject("HESBluetoothDiscovery")){
            if(dict->getCount()!=1 || (hint!=kOSBooleanTrue && hint!=kOSBooleanFalse))
                return kIOReturnBadArgument;
            if(hint==kOSBooleanTrue && (!(s&HesDisplay) || (s&HesDark)))return kIOReturnNotReady;
            hes_bt_foreground(hint==kOSBooleanTrue);
            return kIOReturnSuccess;
        }
        if(!(s&HesDisplay) || (s&HesDark))return kIOReturnNotReady;
#ifdef HES_DFPS
        if(dict->getObject(HES_REFRESH_SET) || dict->getObject(HES_REFRESH_KEEP)){
            const bool keep=dict->getObject(HES_REFRESH_KEEP)!=nullptr;
            auto *v=OSDynamicCast(OSNumber,dict->getObject(keep?HES_REFRESH_KEEP:HES_REFRESH_SET));
            if(dict->getCount()!=1 || !v || (!keep && !hes_valid_selection(v->unsigned64BitValue())))
                return kIOReturnBadArgument;
            return hes_dfps_request(v->unsigned64BitValue(),keep)?kIOReturnSuccess:kIOReturnNotReady;
        }
#endif
#ifdef HES_MOTION_HID
        if(dict->getObject("HESMotionTest")){
            if(dict->getCount()!=1 || dict->getObject("HESMotionTest")!=kOSBooleanTrue)
                return kIOReturnBadArgument;
            return hes_motion_test()?kIOReturnSuccess:kIOReturnNotReady;
        }
#endif
        unsigned cmd=0;
        if(auto *v=OSDynamicCast(OSNumber,dict->getObject("brightness"))){
            if(v->unsigned64BitValue()>HesMaxLevel)return kIOReturnBadArgument;
            cmd=1+v->unsigned32BitValue();
        }else if(dict->getObject("HESBlank")==kOSBooleanTrue){
            cmd=HesBlank;
        }else return kIOReturnUnsupported;
        __atomic_store_n(&hes_panel_request,cmd,__ATOMIC_RELEASE);
        return kIOReturnSuccess;
    }
};
OSDefineMetaClassAndStructors(HesBacklight,IOService)
static HesBacklight *panel;
extern "C" bool hes_backlight_start(){
    void *handle=OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if(!handle)return false;
    hes_light_static_init();
    hes_record("MARK DAILY MANUALLIGHT 1 0 0");
    if(OSMetaClass::postModLoad(handle))return false;
    auto *s=OSTypeAlloc(HesBacklight);
    if(!s || !s->init() || !s->attach(IOService::getPlatform())){
        if(s)s->release();
        return false;
    }
    panel=s;
    s->setName("HesBacklight");
    s->refresh();
    s->registerService();
    return true;
}
extern "C" void hes_backlight_refresh(){if(panel)panel->refresh();}
extern "C" bool hes_connector_publish(HesConnectorInfo *info){
    return panel && info && panel->setProperty(HES_CONNECTOR_PROPERTY,(void *)info,sizeof(*info));
}
