// SPDX-License-Identifier: BSD-2-Clause-Patent
// Same /arm-io connector contract as IcelandLegacyDisplayProbe.cpp, owned
// by the HES port. Register only after the first real HPD. No boot console
// change, second GOP presenter, firmware image or always-on polling loop.
extern "C" void hes_record(const char *);
extern "C" void hes_external_init(void) __asm__("__GLOBAL__sub_I_HesExternalDisplay.cpp");
extern "C" IOService *hes_external_display_allocate(void);
extern "C" bool hes_external_start(void);
static unsigned hesExternalStage;
static IOService *hesExternalHead,*hesExternalNub;
extern "C" bool hes_external_start(void){
    const unsigned last=__atomic_load_n(&hesExternalStage,__ATOMIC_ACQUIRE);
    if(last!=1)return last==3;
    unsigned waiting=1;
    if(!__atomic_compare_exchange_n(&hesExternalStage,&waiting,2u,false,
                                    __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return false;
    IOService *screen=hes_external_display_allocate();
    IOService *nub=new IOService;
    auto *resources=IOService::getResourceService();
    auto *parent=IORegistryEntry::fromPath("/arm-io",gIODTPlane);
    const uint32_t dpi=92;
    const char kind[]="display-subsystem";
    auto *pitch=OSData::withBytes(&dpi,sizeof(dpi));
    auto *type=OSData::withBytes(kind,sizeof(kind));
    bool child=false,started=false,tree=false,attached=false,ok=false;
    if(screen && screen->init() && nub && parent && resources && pitch && type && nub->init()){
        nub->setName("HesDisplayPort");
        if(nub->setProperty("hes-dp-out",1ULL,32) && nub->setProperty("dot-pitch",pitch) &&
           (child=nub->attach(resources)) && (started=nub->start(resources)) &&
           nub->setProperty("device_type",type)){
            nub->setName("dpout-display",gIODTPlane);
            SInt32 score=0;
            if((tree=nub->attachToParent(parent,gIODTPlane)) && screen->probe(nub,&score)==screen &&
               (attached=screen->attach(nub)))ok=screen->start(nub);
        }
    }
    char line[96];
    snprintf(line,sizeof line,"MARK DAILY DPHEAD %u %u %u %u",ok?1u:2u,
             unsigned(started),unsigned(tree),unsigned(attached));
    hes_record(line);
    if(ok){
        hesExternalHead=screen;hesExternalNub=nub;
    }else{
        if(attached)screen->detach(nub);
        if(tree)nub->detachFromParent(parent,gIODTPlane);
        if(started)nub->stop(resources);
        if(child)nub->detach(resources);
        OSSafeReleaseNULL(screen);
        OSSafeReleaseNULL(nub);
    }
    OSSafeReleaseNULL(parent);OSSafeReleaseNULL(pitch);OSSafeReleaseNULL(type);
    // Only a successful register retains callbacks. Failure above has
    // fully unwound this attempt. The role worker owns retry backoff.
    __atomic_store_n(&hesExternalStage,ok?3u:1u,__ATOMIC_RELEASE);
    return ok;
}
