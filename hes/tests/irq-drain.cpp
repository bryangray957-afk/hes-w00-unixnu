#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>
#include "../package/HesIrqDrain.h"
constexpr unsigned ARMCPU_SMP_SLOT_MASK=15,ARMCPU_SMP_SLOTS=16,kIpiSpiBase=1004;
struct ArmCpuCoreStats{unsigned wakeOpen{},deviceInterrupts{};}gCore[16];
struct ArmCpu {unsigned logicalId=6;void interrupt();};
static bool gSpiIpi=true;
static unsigned hes_irq_drain[6],armcpu_irq_phase,armcpu_irq_id,armcpu_irq_long_drains,
    armcpu_irq_drain_most,armcpu_timer_interrupts,armcpu_core_timer[16],
    armcpu_ipi_interrupts,armcpu_core_sgi[16],armcpu_spi_unhandled,armcpu_spi_unhandled_id;
static unsigned lpi[2],ipi,timers,handled;
static void push(unsigned lane,unsigned slot){assert(slot==6 && lane<2);++lpi[lane];}
static auto gHesLpiHandler=push;
static void tick(){++ipi;}
static auto ipi_handler=tick;
static void timerTaken(ArmCpuCoreStats &,bool){}
static void wokenBy(ArmCpuCoreStats &,unsigned){}
static void ipiTaken(ArmCpuCoreStats &,bool){}
static void rtclock_intr(unsigned){++timers;}
static bool spiDispatch(unsigned id){++handled;return id!=990;}
static void panic(const char*,uint64_t){assert(false);}
static std::vector<unsigned> queue;
static unsigned at=0,active=1023,acks=0,reads=0,writes=0,barriers=0;
static constexpr uintptr_t gDist=0x10000;
static unsigned dist[1024]{};
static unsigned take(){
    assert(active==1023);
    if(at==queue.size())return 1023;
    active=queue[at++];return active;
}
static void eoi(unsigned id){
    assert(id==active && active!=1023);active=1023;++acks;
    // Another CPU may overwrite the legacy, shared last-IAR value.
    if(acks==HesIrqDrain::limit)armcpu_irq_id=1008;
}
static unsigned read32(uintptr_t base,unsigned off){
    assert(active==1023 && base==gDist && off<4096 && !(off&3));++reads;return dist[off/4];
}
static void write32(uintptr_t base,unsigned off,unsigned val){
    assert(base==gDist && off>=0x180 && off<0x200 && !(off&3));
    assert((active==1023 || active==990) && val && !(val&(val-1)));
    dist[(off-128)/4]&=~val;++writes;
}
#include "interrupt.inc"
static void run(unsigned n=0){
    at=acks=0;ArmCpu{}.interrupt();assert(!armcpu_irq_phase);
    assert(acks==at && at==(n?n:queue.size()) && active==1023);
}
int main(){
    constexpr unsigned t=HesIrqDrain::threshold,limit=HesIrqDrain::limit;
    constexpr unsigned spi=297,bit=1u<<(spi%32);
    auto &enable=dist[0x100/4+spi/32],&pending=dist[0x200/4+spi/32],&cfg=dist[0xc00/4+spi/16];
    enable=pending=bit;
    queue={0,27,8192,8193,1004,1019,spi};run();
    assert(ipi==3 && lpi[0]==1 && lpi[1]==1 && timers==1 && handled==1 && !reads && !writes);
    queue.assign(t-1,spi);run();run();assert(!reads && !writes);
    queue.clear();
    for(unsigned j=0;j<2*t;++j){queue.push_back(spi);queue.push_back(402);}
    run();assert(!reads && !writes);
    queue.assign(t,spi);
    cfg=2u<<(2*(spi%16));run();assert(reads==1 && !writes);
    cfg=0;enable=0;run();assert(reads==3 && !writes);
    enable=bit;pending=0;run();assert(reads==6 && !writes);
    pending=~0u;run();assert(reads==9 && !writes);
    pending=bit;enable=bit|1u;
    queue.insert(queue.begin()+1,{401,8192,27,1004});queue.push_back(spi);
    run();assert(enable==1 && writes==1 && barriers==1 && hes_irq_drain[0]==1 && hes_irq_drain[1]==spi);
    queue.assign(limit+5,8193);run(limit);
    assert(hes_irq_drain[2]==1 && hes_irq_drain[3]==8193 && hes_irq_drain[5]==limit && writes==1);
    queue.assign(limit+1,27);run(limit);
    assert(hes_irq_drain[2]==2 && hes_irq_drain[3]==27 && writes==1);
    queue.assign(t,0);run();queue.assign(t,1011);run();assert(writes==1 && ipi==4+2*t);
    queue={990};run();assert(writes==2 && armcpu_spi_unhandled==1 && armcpu_spi_unhandled_id==990);
    for(unsigned id=0;id<1024;++id){
        HesIrqDrain probe{};probe.candidate=id;probe.votes=t-1;
        assert(probe.observe(id)==(id>=32 && id<1004));
    }
    puts("HES ArmCpu IRQ bursts, masked/released lines, 1024 IDs, timer, IPI, LPIs and bounded EOIs OK");
}
