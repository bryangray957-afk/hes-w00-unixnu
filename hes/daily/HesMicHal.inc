// SPDX-License-Identifier: BSD-2-Clause-Patent
// The input device runs only while CoreAudio has an input stream open.
// No probe recording. Opening the plug-in or the output device is inert.
#include <dispatch/dispatch.h>
#include "HesMicAbi.h"
static const UInt32 gZeroPeriod=480;
static _Atomic(uint64_t) gOrigin,gSeed,gEpoch;
static _Atomic(UInt32) gIoUsers,gActive=1;
static _Atomic(Float32) gInVolume=SHENG_AUDIO_MIC_DEFAULT_SCALAR;
static Float64 gHostTicksPerFrame;
static AudioServerPlugInHostRef gHost;
static pthread_mutex_t gLock=PTHREAD_MUTEX_INITIALIZER;
static atomic_uint gRefs=1;
static const HesMicRing *gRing;
static io_connect_t gConnect;
static dispatch_source_t gArm;

static int connectService(void) {
    if(gRing)return 0;
    io_service_t service=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching(SHENG_AUDIO_CLASS));
    if(!service)return -1;
    io_connect_t c=IO_OBJECT_NULL;
    kern_return_t rc=IOServiceOpen(service,mach_task_self(),HesMicClientType,&c);
    IOObjectRelease(service);
    if(rc!=KERN_SUCCESS)return -1;
    mach_vm_address_t address=0;
    mach_vm_size_t size=0;
    rc=IOConnectMapMemory64(c,ShengAudioMemoryInput,mach_task_self(),&address,&size,kIOMapAnywhere|kIOMapReadOnly);
    const HesMicRing *r=(const HesMicRing *)(uintptr_t)address;
    if(rc!=KERN_SUCCESS || !address || size!=HesMicBytes || r->magic!=HesMicMagic) {
        if(rc==KERN_SUCCESS)IOConnectUnmapMemory64(c,ShengAudioMemoryInput,mach_task_self(),address);
        IOServiceClose(c);
        return -1;
    }
    // The device is static. Its mapping never changes under the IO thread.
    gRing=r;
    gConnect=c;
    return 0;
}
static int command(uint32_t op) {
    return IOConnectCallScalarMethod(gConnect,op,NULL,0,NULL,NULL)==KERN_SUCCESS?0:-1;
}
// The IO thread only posts a dispatch event. Arm on the first ReadInput
// callback. A delayed event must never start a stopped or reopened stream.
static _Atomic(uint64_t) gRequested,gRetryAfter;
static void armStream(void *unused) {
    (void)unused;
    pthread_mutex_lock(&gLock);
    uint64_t tag=atomic_exchange(&gRequested,0);
    if(tag && tag==atomic_load(&gSeed) && gIoUsers && gActive && !gEpoch &&
       mach_absolute_time()>=atomic_load(&gRetryAfter)) {
        if(!command(ShengAudioStartInput)){
            uint64_t id=__atomic_load_n(&gRing->epoch,__ATOMIC_ACQUIRE);
            if(id)atomic_store(&gEpoch,id);
            else (void)command(ShengAudioStopInput);
        }
        // The kernel refuses capture while dark. Coalesce callbacks
        // without a timer or any recording request after the last read.
        if(!gEpoch && gHostTicksPerFrame>0)
            atomic_store(&gRetryAfter,mach_absolute_time()+(uint64_t)(gHostTicksPerFrame*(HesMicRate/4)));
    }
    pthread_mutex_unlock(&gLock);
}
static int disarm(void) {
    ++gSeed;
    atomic_store(&gRequested,0);
    atomic_store(&gRetryAfter,0);
    return atomic_exchange(&gEpoch,0)?command(ShengAudioStopInput):0;
}
static OSStatus Initialize(AudioServerPlugInDriverRef d,AudioServerPlugInHostRef host) {
    (void)d;
    gHost=host;
    pthread_mutex_lock(&gLock);
    if(!gArm){
        gArm=dispatch_source_create(DISPATCH_SOURCE_TYPE_DATA_OR,0,0,
                              dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0));
        if(gArm){
            dispatch_source_set_event_handler_f(gArm,armStream);
            dispatch_resume(gArm);
        }
    }
    pthread_mutex_unlock(&gLock);
    return gArm?0:kAudioHardwareUnspecifiedError;
}
static OSStatus StartIO(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client) {
    (void)d;(void)client;
    if(o!=kDevice)return kAudioHardwareBadObjectError;
    pthread_mutex_lock(&gLock);
    OSStatus rc=0;
    if(gIoUsers==UINT32_MAX || !gArm || connectService())rc=kAudioHardwareNotRunningError;
    else {
        if(!gIoUsers){
            atomic_store(&gOrigin,mach_absolute_time());
            ++gSeed;
        }
        ++gIoUsers;
    }
    pthread_mutex_unlock(&gLock);
    return rc;
}
static OSStatus StopIO(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client) {
    (void)d;(void)client;
    if(o!=kDevice)return kAudioHardwareBadObjectError;
    pthread_mutex_lock(&gLock);
    int err=0;
    if(gIoUsers && --gIoUsers==0)err=disarm();
    pthread_mutex_unlock(&gLock);
    return err?kAudioHardwareNotRunningError:0;
}
static OSStatus GetZeroTimeStamp(AudioServerPlugInDriverRef d,AudioObjectID o,UInt32 client,
                                 Float64 *frame,UInt64 *host,UInt64 *seed) {
    (void)d;(void)client;
    if(o!=kDevice || !frame || !host || !seed)return kAudioHardwareBadObjectError;
    const uint64_t tag=atomic_load(&gSeed),origin=atomic_load(&gOrigin),now=mach_absolute_time();
    if(!origin || !gIoUsers || !(gHostTicksPerFrame>0))return kAudioHardwareNotRunningError;
    uint64_t n=now>origin?(uint64_t)((now-origin)/(gZeroPeriod*gHostTicksPerFrame)):0;
    *frame=(double)(n*gZeroPeriod);
    *host=origin+(uint64_t)(*frame*gHostTicksPerFrame);
    *seed=tag;
    return 0;
}
static OSStatus WillDoIOOperation(AudioServerPlugInDriverRef d,AudioObjectID o,UInt32 client,UInt32 op,
                                    Boolean *will,Boolean *inPlace) {
    (void)d;(void)client;
    if(o!=kDevice || !will || !inPlace)return kAudioHardwareBadObjectError;
    *will=op==kAudioServerPlugInIOOperationReadInput;
    *inPlace=true;
    return 0;
}
static OSStatus BeginIOOperation(AudioServerPlugInDriverRef d,AudioObjectID o,UInt32 client,UInt32 op,
                                  UInt32 frames,const AudioServerPlugInIOCycleInfo *info) {
    (void)d;(void)o;(void)client;(void)op;(void)frames;(void)info;return 0;
}
static OSStatus DoIOOperation(AudioServerPlugInDriverRef d,AudioObjectID o,AudioObjectID stream,UInt32 client,
                        UInt32 op,UInt32 frames,const AudioServerPlugInIOCycleInfo *info,void *data,void *other) {
    (void)d;(void)client;(void)other;
    if(o!=kDevice || stream!=kInStream || op!=kAudioServerPlugInIOOperationReadInput)
        return kAudioHardwareUnsupportedOperationError;
    if(!data || !info || frames>HesMicFrames)return kAudioHardwareBadPropertySizeError;
    size_t bytes=frames*sizeof(Float32);
    const uint64_t seed=atomic_load(&gSeed);
    if(!frames || !gIoUsers || !gActive || !gArm || !gRing){memset(data,0,bytes);return 0;}
    uint64_t epoch=atomic_load(&gEpoch);
    if(epoch && epoch!=__atomic_load_n(&gRing->epoch,__ATOMIC_ACQUIRE)){
        // Sleep revokes the mapping's epoch even if the application has
        // not closed the stream. Never adopt an epoch we did not start.
        memset(data,0,bytes);
        if(seed!=atomic_load(&gSeed) || !atomic_compare_exchange_strong(&gEpoch,&epoch,0))return 0;
        epoch=0;
    }
    if(!epoch){
        memset(data,0,bytes);
        uint64_t empty=0;
        if(mach_absolute_time()>=atomic_load(&gRetryAfter) && seed==atomic_load(&gSeed) &&
           atomic_compare_exchange_strong(&gRequested,&empty,seed))dispatch_source_merge_data(gArm,1);
        return 0;
    }
    const AudioTimeStamp *ts=&info->mInputTime;
    uint64_t host=ts->mHostTime;
    if(!(ts->mFlags&kAudioTimeStampHostTimeValid) || !host){
        double t=(double)atomic_load(&gOrigin)+ts->mSampleTime*gHostTicksPerFrame;
        if(!(t>=0 && t<0x1p64)){memset(data,0,bytes);return 0;}
        host=(uint64_t)t;
    }
    float gain=sheng_mic_linear_gain(atomic_load(&gInVolume));
    hes_mic_read(gRing,epoch,host,gHostTicksPerFrame,gain,data,frames);
    if(seed!=atomic_load(&gSeed) || epoch!=atomic_load(&gEpoch))memset(data,0,bytes);
    return 0;
}
