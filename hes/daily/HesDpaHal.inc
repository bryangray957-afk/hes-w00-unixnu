// SPDX-License-Identifier: BSD-2-Clause-Patent
// DisplayPort is optional. The CoreAudio device list is empty until a real
// trained monitor advertises stereo PCM. IOService notices drive hot-plug.
#include <IOKit/IOMessage.h>
#include <dispatch/dispatch.h>
#include "HesDpaAbi.h"
static const UInt32 gZeroPeriod=HesDpaPeriod;
static _Atomic(uint64_t) gOrigin,gSeed;
static unsigned gRestarts; // protected by gLock, one clean restart per session
static _Atomic(UInt32) gIoUsers,gActive=1,gPlug,gStream;
static _Atomic(Float32) gOutVolume=0.5f;
static Float64 gHostTicksPerFrame;
static AudioServerPlugInHostRef gHost;
static pthread_mutex_t gLock=PTHREAD_MUTEX_INITIALIZER;
static atomic_uint gRefs=1;
static HesDpaRing *gRing;
static io_connect_t gConnect;
static io_iterator_t gMatch;
static io_object_t gInterest;
static IONotificationPortRef gNotify;
static dispatch_queue_t gEvents;

static int command(uint32_t op){
    return gConnect && IOConnectCallScalarMethod(gConnect,op,NULL,0,NULL,NULL)==KERN_SUCCESS?0:-1;
}
static int disarm(void){
    ++gSeed;
    const UInt32 prior=atomic_exchange(&gStream,0);
    atomic_store(&gOrigin,0);
    ++gSeed;
    return prior?command(ShengAudioStopOutput):0;
}
static int arm(void){
    if(!gRing || !gPlug || gPlug!=__atomic_load_n(&gRing->attached,__ATOMIC_ACQUIRE))return -1;
    if(!gActive || gStream)return 0;
    if(command(ShengAudioStartOutput))return -1;
    UInt32 id=__atomic_load_n(&gRing->stream,__ATOMIC_ACQUIRE);
    if(!id || gPlug!=__atomic_load_n(&gRing->attached,__ATOMIC_ACQUIRE)){
        (void)command(ShengAudioStopOutput);
        return -1;
    }
    ++gSeed;
    atomic_store(&gOrigin,mach_absolute_time());
    atomic_store(&gStream,id);
    ++gSeed;
    return 0;
}
static void updateOutput(void){
    pthread_mutex_lock(&gLock);
    UInt32 now=gRing?__atomic_load_n(&gRing->attached,__ATOMIC_ACQUIRE):0;
    UInt32 was=atomic_exchange(&gPlug,now);
    const bool revoked=now && now==was && gStream &&
        !__atomic_load_n(&gRing->stream,__ATOMIC_ACQUIRE);
    if(revoked){
        // A confirmed clean graph close can leave the same monitor
        // attached. Re-arm once for active clients, never after unplug.
        (void)disarm();
        if(gIoUsers && gActive && (gRestarts++ || arm()))gIoUsers=0;
    }else if(now!=was){
        gRestarts=0;
        (void)disarm();
        // A mode change can assign another ticket while the same client
        // is playing. A physical unplug ends all references to that device.
        // A short disconnect can coalesce into a nonzero -> nonzero
        // callback. Only a mode change on the same sink may auto-resume.
        if(!now || (now>>16)!=(was>>16))gIoUsers=0;
        else if(was && gIoUsers && gActive && arm())gIoUsers=0;
    }
    AudioServerPlugInHostRef host=gHost;
    pthread_mutex_unlock(&gLock);
    if(!host || (was==now && !revoked))return;
    const AudioObjectPropertyAddress props[]={
        {kAudioPlugInPropertyDeviceList,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain},
        {kAudioObjectPropertyOwnedObjects,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain}
    };
    const AudioObjectPropertyAddress alive={kAudioDevicePropertyDeviceIsAlive,
        kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
    if(was)host->PropertiesChanged(host,kDevice,1,&alive);
    host->PropertiesChanged(host,kPlugIn,2,props);
}
static void changed(void *p,io_service_t service,natural_t type,void *arg){
    (void)p;(void)service;(void)arg;
    if(type==kIOMessageServicePropertyChange)updateOutput();
}
static void matchOutput(void *p,io_iterator_t iter){
    (void)p;
    io_service_t service;
    while((service=IOIteratorNext(iter))){
        io_connect_t c=IO_OBJECT_NULL;
        pthread_mutex_lock(&gLock);
        if(!gRing && IOServiceOpen(service,mach_task_self(),HesDpaClientType,&c)==KERN_SUCCESS){
            mach_vm_address_t addr=0;
            mach_vm_size_t size=0;
            kern_return_t rc=IOConnectMapMemory64(c,ShengAudioMemoryOutput,mach_task_self(),&addr,&size,kIOMapAnywhere);
            HesDpaRing *r=(HesDpaRing *)(uintptr_t)addr;
            if(rc==KERN_SUCCESS && r && size==HesDpaBytes && r->magic==HesDpaMagic &&
               IOServiceAddInterestNotification(gNotify,service,kIOGeneralInterest,changed,NULL,&gInterest)==KERN_SUCCESS){
                // The kernel provider is resident. Cable removal only
                // revokes the stream, never the mapping under the IO thread.
                gRing=r;
                gConnect=c;
            }else{
                if(rc==KERN_SUCCESS)IOConnectUnmapMemory64(c,ShengAudioMemoryOutput,mach_task_self(),addr);
                IOServiceClose(c);
            }
        }
        pthread_mutex_unlock(&gLock);
        IOObjectRelease(service);
        updateOutput();
    }
}
static void initialMatch(void *p){matchOutput(p,gMatch);}
static OSStatus Initialize(AudioServerPlugInDriverRef driver,AudioServerPlugInHostRef host){
    (void)driver;
    if(!host)return kAudioHardwareIllegalOperationError;
    pthread_mutex_lock(&gLock);
    gHost=host;
    if(!gNotify){
        gNotify=IONotificationPortCreate(kIOMainPortDefault);
        if(!gEvents)gEvents=dispatch_queue_create("org.unixnu.hes.dpa",DISPATCH_QUEUE_SERIAL);
        if(gNotify && (!gEvents || IOServiceAddMatchingNotification(gNotify,kIOFirstMatchNotification,
                IOServiceMatching(SHENG_AUDIO_CLASS),matchOutput,NULL,&gMatch)!=KERN_SUCCESS)){
            IONotificationPortDestroy(gNotify);gNotify=NULL;
        }
        if(gNotify){
            IONotificationPortSetDispatchQueue(gNotify,gEvents);
            dispatch_async_f(gEvents,NULL,initialMatch);
        }
    }
    int ok=gNotify!=NULL;
    pthread_mutex_unlock(&gLock);
    return ok?0:kAudioHardwareUnspecifiedError;
}
static OSStatus StartIO(AudioServerPlugInDriverRef driver,AudioObjectID obj,UInt32 client){
    (void)driver;(void)client;
    if(obj!=kDevice)return kAudioHardwareBadObjectError;
    pthread_mutex_lock(&gLock);
    if(!gIoUsers)gRestarts=0;
    int rc=!gPlug || gIoUsers==UINT32_MAX || (!gIoUsers && arm());
    if(!rc)++gIoUsers;
    pthread_mutex_unlock(&gLock);
    return rc?kAudioHardwareNotRunningError:0;
}
static OSStatus StopIO(AudioServerPlugInDriverRef driver,AudioObjectID obj,UInt32 client){
    (void)driver;(void)client;
    if(obj!=kDevice)return kAudioHardwareBadObjectError;
    pthread_mutex_lock(&gLock);
    int rc=gIoUsers && --gIoUsers==0?disarm():0;
    pthread_mutex_unlock(&gLock);
    return rc?kAudioHardwareNotRunningError:0;
}
static OSStatus GetZeroTimeStamp(AudioServerPlugInDriverRef driver,AudioObjectID obj,UInt32 client,
                                Float64 *frame,UInt64 *host,UInt64 *seed){
    (void)driver;(void)client;
    if(obj!=kDevice || !frame || !host || !seed)return kAudioHardwareBadObjectError;
    const uint64_t generation=atomic_load(&gSeed),origin=atomic_load(&gOrigin),now=mach_absolute_time();
    if((generation&1) || !origin || !gIoUsers || !gPlug || !gStream ||
       !(gHostTicksPerFrame>0) || generation!=atomic_load(&gSeed))return kAudioHardwareNotRunningError;
    uint64_t n=now>origin?(uint64_t)((now-origin)/(gZeroPeriod*gHostTicksPerFrame)):0;
    *frame=(double)(n*gZeroPeriod);
    *host=origin+(uint64_t)(*frame*gHostTicksPerFrame);
    *seed=generation;
    return 0;
}
static OSStatus WillDoIOOperation(AudioServerPlugInDriverRef d,AudioObjectID o,UInt32 c,UInt32 op,
                                  Boolean *will,Boolean *inPlace){
    (void)d;(void)c;
    if(o!=kDevice || !will || !inPlace)return kAudioHardwareBadObjectError;
    *will=op==kAudioServerPlugInIOOperationWriteMix;
    *inPlace=true;return 0;
}
static OSStatus BeginIOOperation(AudioServerPlugInDriverRef d,AudioObjectID o,UInt32 c,UInt32 op,
                                  UInt32 n,const AudioServerPlugInIOCycleInfo *info){
    (void)d;(void)o;(void)c;(void)op;(void)n;(void)info;return 0;
}
static OSStatus DoIOOperation(AudioServerPlugInDriverRef d,AudioObjectID o,AudioObjectID s,UInt32 c,
                         UInt32 op,UInt32 n,const AudioServerPlugInIOCycleInfo *info,void *buffer,void *other){
    (void)d;(void)c;(void)info;(void)other;
    if(o!=kDevice || s!=kOutStream || op!=kAudioServerPlugInIOOperationWriteMix)
        return kAudioHardwareUnsupportedOperationError;
    if(!buffer || n>HesDpaFrames)return kAudioHardwareBadPropertySizeError;
    const UInt32 stream=gStream,plug=gPlug;
    if(!stream || !plug || !gActive || !gIoUsers)return 0;
    HesDpaRing *r=gRing;
    if(!r || stream!=__atomic_load_n(&r->stream,__ATOMIC_ACQUIRE) ||
       plug!=__atomic_load_n(&r->attached,__ATOMIC_ACQUIRE))return kAudioHardwareNotRunningError;
    const uint64_t old=__atomic_load_n(&r->produced,__ATOMIC_RELAXED);
    const uint64_t used=__atomic_load_n(&r->consumed,__ATOMIC_ACQUIRE);
    if(old<used || old-used>HesDpaFrames-n || old>UINT64_MAX-n)return 0;
    const Float32 *src=buffer;
    Float32 vol=gOutVolume;
    Float32 gain=vol>0?powf(10.f,sheng_volume_to_db(vol)*0.05f):0;
    for(UInt32 i=0;i<n;i++){
        int16_t *dst=r->pcm[(old+i)%HesDpaFrames];
        dst[0]=sheng_audio_quantize(src[i*2]*gain,0,0);
        dst[1]=sheng_audio_quantize(src[i*2+1]*gain,0,0);
    }
    if(gStream==stream && __atomic_load_n(&r->stream,__ATOMIC_ACQUIRE)==stream){
        uint64_t before=old;
        __atomic_compare_exchange_n(&r->produced,&before,old+n,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
    }
    return 0;
}
