// Exercise the production Iris metadata checks and interrupt code, without
// hardware. The fixture supplies MMIO, the scheduler and firmware callbacks.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cerrno>
using IOByteCount=uint64_t;
using IOOptionBits=unsigned;
enum { kIODirectionInOut=1,kIOMemoryPhysicallyContiguous=2,kIOReturnSuccess=0,
       kIOMemoryMapperNone=0,kernel_task=0,kCarveout=0x20000,kCarveoutSize=4096,
       QCOM_IRIS_PAS_ID=9,QCOM_SCM_SVC_PIL=10,QCOM_SCM_PAS_INIT_IMAGE=11,
       QCOM_SCM_PAS_MEM_SETUP=12,QCOM_SCM_PAS_SHUTDOWN=14 };
enum Failure { Normal, Image, Span, Empty, Large, Descriptor, Prepare, NoVA, Metadata,
               NullPA, Unaligned, Short, Overflow, Init, Setup, Later };
static Failure fault;
struct Counters {unsigned allocated,prepared,completed,released,init,shutdown;};
static Counters count;
static uint8_t page[8192];
static void hes_video_log(const char *,...){}
struct ScmResult {int x0,x1;};
static bool scmOk(ScmResult r){return !r.x0;}
static ScmResult scm(unsigned,unsigned op,unsigned,uint64_t,uint64_t addr,uint64_t,uint64_t,int=0){
    if(op==QCOM_SCM_PAS_INIT_IMAGE){assert(addr==8192 && count.prepared);++count.init;}
    if(op==QCOM_SCM_PAS_SHUTDOWN){assert(count.init);++count.shutdown;}
    return {(op==QCOM_SCM_PAS_INIT_IMAGE && fault==Init) ||
            (op==QCOM_SCM_PAS_MEM_SETUP && fault==Setup),0};
}
struct IOBufferMemoryDescriptor {
    static IOBufferMemoryDescriptor *inTaskWithPhysicalMask(unsigned,unsigned,uint64_t,uint64_t){
        if(fault==Descriptor)return nullptr;
        ++count.allocated;return new IOBufferMemoryDescriptor;
    }
    int prepare(){if(fault==Prepare)return 1;++count.prepared;return 0;}
    uint8_t *getBytesNoCopy(){return fault==NoVA?nullptr:page;}
    uint64_t getPhysicalSegment(int,IOByteCount *bytes,unsigned){
        *bytes=fault==Short?4095:4096;
        return fault==NullPA?0:fault==Unaligned?8193:fault==Overflow?UINT64_MAX-4095:8192;
    }
    void complete(){assert(count.prepared);++count.completed;}
    void release(){++count.released;delete this;}
};
struct QcomMdtImage {bool relocatable=true;};
struct Window {};
#define IOMallocType(t) (fault==Image?nullptr:new t)
#define IOFreeType(p,t) delete p
static int qcom_mdt_parse(QcomMdtImage *,uint64_t,int,int){return 0;}
static uint64_t qcom_mdt_span(QcomMdtImage *){return fault==Span?8192:4096;}
static uint64_t qcom_mdt_metadata_size(QcomMdtImage *){return fault==Empty?0:fault==Large?8193:4096;}
static int qcom_mdt_metadata(QcomMdtImage *,int,int,uint8_t *,uint64_t){return fault==Metadata;}
static void cleanToPoc(uint8_t *,uint64_t){}
static int testMeta(){
    int rc=0;
    constexpr int file=0,fileRead=0;
    constexpr uint64_t size=8192;
#include "video-meta.inc"
    (void)region;
    if(fault==Later)rc=-EIO;
#include "video-clean.inc"
    return rc;
}
struct {unsigned irqDepth,irqPending,irqLock,lock,core;} v;
using IOInterruptState=unsigned;
using event_t=void *;
using wait_result_t=int;
enum {kIntid=7, THREAD_UNINT,THREAD_AWAKENED,THREAD_CONTINUE_NULL};
static unsigned native_video_stats[8],wakes,blocks,consumed;
static bool locked,masked;
static unsigned IOSimpleLockLockDisableInterrupt(unsigned){assert(!locked);locked=true;return 0;}
static void IOSimpleLockUnlockEnableInterrupt(unsigned,unsigned){assert(locked);locked=false;}
static void armcpu_spi_mask(unsigned n,bool m){assert(n==kIntid && locked);masked=m;}
static void thread_wakeup(event_t){++wakes;}
static void IOLockLock(unsigned){}
static void IOLockUnlock(unsigned){}
static int current_thread(){return 0;}
static void thread_set_thread_name(int,const char *){}
static void assert_wait(event_t,unsigned){}
static void clear_wait(int,unsigned){}
static bool qcom_iris_core_thread(unsigned *){++consumed;return true;}
static void note(){}
struct Done{};
static void thread_block(unsigned){if(++blocks>1)throw Done{};}
#include "video-irq.inc"
int main(){
    for(unsigned i=Normal;i<=Later;i++){
        count={};fault=Failure(i);
        assert((testMeta()==0)==(fault==Normal));
        assert(count.completed==count.prepared && count.allocated==count.released);
        assert(count.init==unsigned(fault==Normal || fault>=Init));
        assert(count.shutdown==unsigned(fault>Init));
    }
    v.irqDepth=1;
    primary(nullptr);
    assert(masked && !wakes && !v.irqPending && v.irqDepth==1);
    enableIrq(nullptr);assert(!masked);
    primary(nullptr);primary(nullptr);assert(masked && wakes==1 && v.irqDepth==1);
    disableIrq(nullptr);
    try{irqThread(nullptr,0);}catch(const Done &){}
    assert(consumed==1 && !v.irqPending && masked && v.irqDepth==1);
    enableIrq(nullptr);assert(!masked && !v.irqDepth);
    puts("HES Iris metadata 16 outcomes, early IRQ, duplicate and spurious wake OK");
}
