// SPDX-License-Identifier: BSD-2-Clause-Patent
// Intentional local stub for a synthetic AudioServerPlugIn IO cycle.
// No recording permission, live service connection or microphone used.
#include <assert.h>
#include <unistd.h>
#include <stdio.h>
#include <IOKit/IOKitLib.h>
#include "HesMicAbi.h"
#include "ShengAudioAbi.h"
static HesMicRing memory;
static unsigned started,stopped;
static kern_return_t request(mach_port_t c,uint32_t op,const uint64_t *input,uint32_t n,uint64_t *out,uint32_t *m){
    assert(c==11 && !input && !n && !out && !m);
    if(op==ShengAudioStartInput)hes_mic_reset(&memory,++started);
    else {assert(op==ShengAudioStopInput);hes_mic_reset(&memory,0);++stopped;}
    return KERN_SUCCESS;
}
#define IOConnectCallScalarMethod request
#define IOServiceGetMatchingService(a,b) (abort(),(io_service_t)0)
#include "HesMicrophone.c"
static OSStatus prop(UInt32 o,UInt32 sel,UInt32 scope,UInt32 *out,UInt32 cap,void *data){
    AudioObjectPropertyAddress a={sel,scope,kAudioObjectPropertyElementMain};
    return GetPropertyData(NULL,o,0,&a,0,NULL,cap,out,data);
}
int main(void){
    gHostTicksPerFrame=400;
    memory.magic=HesMicMagic;gRing=&memory;gConnect=11;
    assert(!Initialize(NULL,NULL));
    assert(!started && !stopped);
    UInt32 values[5]={},len=0;
    assert(!prop(kDevice,kAudioDevicePropertyStreams,kAudioObjectPropertyScopeOutput,&len,sizeof values,values) && !len);
    assert(!prop(kDevice,kAudioDevicePropertyStreams,kAudioObjectPropertyScopeInput,&len,sizeof values,values));
    assert(len==4 && values[0]==kInStream);
    assert(!prop(kDevice,kAudioObjectPropertyControlList,kAudioObjectPropertyScopeInput,&len,sizeof values,values));
    assert(len==4 && values[0]==kInVolume);
    AudioStreamBasicDescription f={};
    assert(!prop(kInStream,kAudioStreamPropertyPhysicalFormat,kAudioObjectPropertyScopeGlobal,&len,sizeof f,&f));
    assert(f.mChannelsPerFrame==1 && f.mSampleRate==48000 && f.mBitsPerChannel==32);
    Boolean will=0,inPlace=0;
    assert(!WillDoIOOperation(NULL,kDevice,0,kAudioServerPlugInIOOperationWriteMix,&will,&inPlace) && !will);
    assert(!WillDoIOOperation(NULL,kDevice,0,kAudioServerPlugInIOOperationReadInput,&will,&inPlace) && will);
    assert(!StartIO(NULL,kDevice,1) && !StartIO(NULL,kDevice,2) && !started);
    float output[64]={};
    AudioServerPlugInIOCycleInfo info={};
    UInt32 op=kAudioServerPlugInIOOperationReadInput;
    assert(!DoIOOperation(NULL,kDevice,kInStream,1,op,64,&info,output,NULL));
    for(unsigned i=0;i<200 && !atomic_load(&gEpoch);i++)usleep(1000);
    assert(atomic_load(&gEpoch)==1 && started==1);
    int16_t signal[64]={12000,-12000};
    info.mInputTime.mHostTime=mach_absolute_time();
    info.mInputTime.mFlags=kAudioTimeStampHostTimeValid;
    assert(hes_mic_publish(&memory,1,info.mInputTime.mHostTime,signal,64));
    assert(!DoIOOperation(NULL,kDevice,kInStream,1,op,64,&info,output,NULL));
    assert(output[0]>0 && output[1]<0);
    assert(!StopIO(NULL,kDevice,1) && !stopped);
    uint64_t expired=atomic_load(&gSeed);
    assert(!StopIO(NULL,kDevice,2) && stopped==1 && !memory.samples[0]);
    assert(!StartIO(NULL,kDevice,3));
    atomic_store(&gRequested,expired);
    armStream(NULL);
    assert(!gEpoch && started==1);
    assert(!DoIOOperation(NULL,kDevice,kInStream,3,op,64,&info,output,NULL) && output[0]==0);
    for(unsigned i=0;i<200 && !atomic_load(&gEpoch);i++)usleep(1000);
    assert(atomic_load(&gEpoch)==2);
    // Kernel revokes AMIC during blanking without stopping the IO client.
    hes_mic_reset(&memory,0);
    output[0]=1;
    assert(!DoIOOperation(NULL,kDevice,kInStream,3,op,64,&info,output,NULL) && !output[0]);
    for(unsigned i=0;i<200 && !atomic_load(&gEpoch);i++)usleep(1000);
    assert(atomic_load(&gEpoch)==3 && started==3);
    assert(hes_mic_publish(&memory,3,info.mInputTime.mHostTime,signal,64));
    assert(!DoIOOperation(NULL,kDevice,kInStream,3,op,64,&info,output,NULL) && output[0]>0);
    UInt32 off=0;
    AudioObjectPropertyAddress a={kAudioStreamPropertyIsActive,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
    assert(!SetPropertyData(NULL,kInStream,0,&a,0,NULL,4,&off));
    assert(!gEpoch && stopped==2 && !memory.epoch);
    assert(!StopIO(NULL,kDevice,3) && stopped==2);
    puts("HES mono input HAL, no boot or playback capture, first read, two clients and stale arm OK");
}
