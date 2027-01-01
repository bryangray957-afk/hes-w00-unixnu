// HES .117 and the packaged /psci node both use SMC. Resolve the conduit
// once while IOKit is live, following BaldurArmCpu's PE_halt_restart hook.
#include <libkern/c++/OSData.h>
#include "HesSystemPower.h"

static_assert(kPEHaltCPU==hes::psci::halt && kPERestartCPU==hes::psci::restart &&
              kPEUPSDelayHaltCPU==hes::psci::upsHalt,"unexpected platform event numbering");

static unsigned hesPsciCaps;
static int32_t hesPsciVersion;

static inline int32_t hesPsciCall(uint32_t fn,uint32_t arg){
    register uint64_t x0 __asm__("x0")=fn;
    register uint64_t x1 __asm__("x1")=arg;
    register uint64_t x2 __asm__("x2")=0;
    register uint64_t x3 __asm__("x3")=0;
    __asm__ volatile("dsb sy\n\tsmc #0" : "+r"(x0),"+r"(x1),"+r"(x2),"+r"(x3)
        :: "x4","x5","x6","x7","x8","x9","x10","x11","x12","x13","x14","x15","x16","x17","cc","memory");
    return static_cast<int32_t>(x0);
}

// No registry, allocation, locks, console, SPMI or boot reason writes here.
// A successful system transition never returns. Even if firmware returns
// zero, report failure to the caller without attempting another operation.
extern "C" __attribute__((noinline)) int hes_system_transition(unsigned type){
    const unsigned fn=hes::psci::select(type,__atomic_load_n(&hesPsciCaps,__ATOMIC_ACQUIRE));
    if(fn)(void)hesPsciCall(fn,0);
    return -1;
}

static bool hesPowerOwner(){
    return __atomic_load_n(&PE_halt_restart,__ATOMIC_ACQUIRE)==&hes_system_transition;
}

// Single boot worker only. An already installed or concurrently claimed
// platform hook always wins. Publish the capabilities before the callback.
extern "C" __attribute__((noinline)) unsigned hes_psci_attach(){
    if(__atomic_load_n(&PE_halt_restart,__ATOMIC_ACQUIRE))return 0;
    const auto available=hes::psci::probe(hesPsciCall);
    hesPsciVersion=available.version;
    if(!available.mask)return 0;
    __atomic_store_n(&hesPsciCaps,available.mask,__ATOMIC_RELEASE);
    int (*empty)(unsigned)=nullptr;
    return __atomic_compare_exchange_n(&PE_halt_restart,&empty,&hes_system_transition,false,
                                      __ATOMIC_RELEASE,__ATOMIC_RELAXED)?available.mask:0;
}

static void hesInstallPower(){
    auto *node=IORegistryEntry::fromPath("/psci",gIODTPlane);
    if(!node)return;
    auto *method=OSDynamicCast(OSData,node->getProperty("method"));
    const bool smc=method && method->getLength()==4 && !memcmp(method->getBytesNoCopy(),"smc",4);
    node->release();
    if(!smc)return;
    const unsigned mask=hes_psci_attach();
    if(!mask)return;
    if(auto *root=IOService::getPlatform()){
        root->setProperty("HESPowerOffReady",bool(mask&hes::psci::off));
        root->setProperty("HESRestartReady",bool(mask&hes::psci::reset));
    }
}
