// SPDX-License-Identifier: BSD-2-Clause-Patent
// CoreBrightness front end following Sheng AppleARMBacklight.cpp (macOS)
// and IcelandBacklight.cpp. The HES diagnostics service is independent.
// Only the existing HD224 display work loop can send panel commands.
class HesSystemLight : public IOService {
    OSDeclareDefaultStructors(HesSystemLight)
    const OSMetaClass *compat=nullptr;
    unsigned last=~0u;
    static bool entitled(const char *name){
        OSObject *v=IOUserClient::copyClientEntitlement(current_task(),name);
        bool yes=v==kOSBooleanTrue;
        OSSafeReleaseNULL(v);
        return yes;
    }
    static unsigned caller(){
        if(IOUserClient::clientHasPrivilege(current_task(),kIOClientPrivilegeLocalUser)==kIOReturnSuccess ||
           IOUserClient::clientHasPrivilege(current_task(),kIOClientPrivilegeAdministrator)==kIOReturnSuccess)return 1;
        // Both non-console services have these signed privileges on 26C5035r.
        // Accept only the three bounded display requests handled below.
        if(entitled("com.apple.private.SkyLight.brightnesscontrol"))return 2;
        if(entitled("com.apple.internal.display-params-access-privileged"))return 3;
        return 0;
    }
    static bool put(OSDictionary *d,const char *key,unsigned v){
        OSNumber *n=OSNumber::withNumber((unsigned long long)v,32);
        if(!n)return false;
        bool ok=d->setObject(key,n);
        n->release();return ok;
    }
    static bool parameter(OSDictionary *d,const char *key,unsigned lo,unsigned hi,unsigned v){
        auto *b=OSDictionary::withCapacity(3);
        if(!b)return false;
        bool ok=put(b,"min",lo) && put(b,"max",hi) && put(b,"value",v) && d->setObject(key,b);
        b->release();return ok;
    }
    bool blob(const char *key,const void *p,unsigned size){
        auto *b=OSData::withBytes(p,size);
        if(!b)return false;
        bool ok=setProperty(key,b);
        b->release();return ok;
    }
    bool calibration(){
        uint32_t fixed[hes::lastStep+1];
        for(unsigned i=0;i<=hes::lastStep;++i)fixed[i]=hes::lightCurve[i]<<16;
        uint8_t direct=1;
        auto *cal=OSDictionary::withCapacity(6);
        if(!cal)return false;
        bool ok=put(cal,"lMinPanel",fixed[0]) && put(cal,"lMidPanel",fixed[12]) &&
            put(cal,"lMaxPanel",fixed[16]) && put(cal,"lMinProduct",fixed[0]) &&
            put(cal,"lMidProduct",fixed[12]) && put(cal,"lMaxProduct",fixed[16]) &&
            setProperty("backlight-calibration-parameters",cal) &&
            blob("backlight-marketing-table",fixed,sizeof fixed) &&
            blob("LmaxProduct",fixed+16,4) && setProperty("LminProduct",(unsigned long long)hes::lightCurve[0],32) &&
            setProperty("LmidProduct",(unsigned long long)hes::lightCurve[12],32) &&
            blob("force-brightness-control",&direct,1);
        cal->release();return ok;
    }
public:
    bool refresh(){
        const unsigned x=__atomic_load_n(&hes_panel_position,__ATOMIC_ACQUIRE);
        if(x==last)return true;
        if(x>hes::maxLight)return false;
        auto *d=OSDictionary::withCapacity(2);
        if(!d)return false;
        unsigned milli=unsigned((uint64_t(hes::lightNits(x))*1000+32768)>>16);
        bool ok=parameter(d,"brightness",0,hes::maxLight,x) &&
                parameter(d,"BrightnessMilliNits",hes::lightCurve[0]*1000,hes::lightCurve[16]*1000,milli) &&
                setProperty("IODisplayParameters",d);
        if(ok)last=x;
        d->release();return ok;
    }
    bool publish(){
        const OSSymbol *name=OSSymbol::withCString("AppleARMBacklight");
        const OSMetaClass *cls=name?OSMetaClass::getMetaClassWithName(name):nullptr;
        OSSafeReleaseNULL(name);
        if(!cls || !calibration() || !refresh())return false;
        // CoreBrightness pairs backlight-control and IOObjectConformsTo.
        // Never expose the flag alone or change an existing driver's vtable.
        setName("AppleARMBacklight");
        __atomic_store_n(&compat,cls,__ATOMIC_RELEASE);
        if(!setProperty("backlight-control",true)){
            __atomic_store_n(&compat,(const OSMetaClass *)nullptr,__ATOMIC_RELEASE);
            return false;
        }
        registerService();return true;
    }
    IOReturn setProperties(OSObject *obj) override {
        auto *d=OSDynamicCast(OSDictionary,obj);
        if(!d)return kIOReturnBadArgument;
        const unsigned writer=caller();
        if(!writer){
            static unsigned rejected=0;
            if(!__atomic_exchange_n(&rejected,1,__ATOMIC_RELAXED))hes_record("MARK DAILY SYSTEMLIGHT -2 0 0");
            return kIOReturnNotPrivileged;
        }
        unsigned s=__atomic_load_n(&hes_panel_status,__ATOMIC_ACQUIRE);
        if(!(s&HesDisplay) || (s&HesDark))return kIOReturnNotReady;
        unsigned ms=0,cmd=0;
        if(auto *fade=OSDynamicCast(OSNumber,d->getObject("FadePeriod")))
            ms=unsigned((uint64_t(fade->unsigned32BitValue())*1000)>>16);
        if(auto *n=OSDynamicCast(OSNumber,d->getObject("brightness-nits"))){
            int32_t v=int32_t(n->unsigned32BitValue());
            cmd=hes::fineCommand(hes::fromNits(v<0?0:unsigned(v)),ms);
        }else if(auto *b=OSDynamicCast(OSNumber,d->getObject("brightness"))){
            if(b->unsigned64BitValue()>hes::maxLight)return kIOReturnBadArgument;
            cmd=hes::fineCommand(b->unsigned32BitValue(),ms);
        }else return kIOReturnUnsupported;
        static unsigned seen=0;
        if(!(__atomic_fetch_or(&seen,1u<<writer,__ATOMIC_RELAXED)&(1u<<writer))){
            char line[72];
            snprintf(line,sizeof line,"MARK DAILY LIGHTOWNER %u %u %u",writer,
                     d->getObject("brightness-nits")?1u:(d->getObject("brightness")?2u:3u),ms);
            hes_record(line);
        }
        // A combined update may still carry a valid manual level.
        __atomic_store_n(&hes_panel_request,cmd,__ATOMIC_RELEASE);
        static unsigned requests=0;
        unsigned count=__atomic_add_fetch(&requests,1,__ATOMIC_RELAXED);
        if(count<=4 || !(count&63)){
            char buf[80];
            snprintf(buf,sizeof buf,"MARK DAILY SYSTEMLIGHT 2 %u %u",count,cmd&65535);
            hes_record(buf);
        }
        return kIOReturnSuccess;
    }
};
HesSystemLight::MetaClass HesSystemLight::gMetaClass;
const OSMetaClass *const HesSystemLight::metaClass=&HesSystemLight::gMetaClass;
const OSMetaClass *const HesSystemLight::superClass=&IOService::gMetaClass;
HesSystemLight::HesSystemLight(const OSMetaClass *meta):IOService(meta){}
HesSystemLight::~HesSystemLight(){}
const OSMetaClass *HesSystemLight::getMetaClass() const {
    auto *c=__atomic_load_n(&compat,__ATOMIC_ACQUIRE);
    return c?c:&gMetaClass;
}
OSMetaClassConstructorInit(HesSystemLight,IOService, )
OSDefineDefaultStructors(HesSystemLight,IOService)
static HesSystemLight *systemLight;
static void refreshNative(unsigned state){
    if(!(state&HesDisplay))return;
    if(systemLight){systemLight->refresh();return;}
    static unsigned attempts=0;
    if(attempts>=6)return;
    ++attempts;
    auto *light=OSTypeAlloc(HesSystemLight);
    if(light && light->init() && light->attach(IOService::getPlatform())){
        if(light->publish()){
            systemLight=light;
            hes_record("MARK DAILY SYSTEMLIGHT 1 0 0");
            return;
        }
        light->detach(IOService::getPlatform());
    }
    if(light)light->release();
    if(attempts==6)hes_record("MARK DAILY SYSTEMLIGHT -1 0 0");
}
