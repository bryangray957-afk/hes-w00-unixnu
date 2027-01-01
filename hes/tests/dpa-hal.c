// SPDX-License-Identifier: BSD-2-Clause-Patent
// Synthetic IO cycles only. No registry enumeration, physical sound or mic.
#include <assert.h>
#include <stdio.h>
#include <IOKit/IOKitLib.h>
#include "HesDpaAbi.h"
#include "ShengAudioAbi.h"
static HesDpaRing memory;
static unsigned starts,stops;
static kern_return_t request(mach_port_t c,uint32_t op,const uint64_t *in,uint32_t n,uint64_t *out,uint32_t *m){
    assert(c==77 && !n && !in && !out && !m);
    if(op==ShengAudioStartOutput){
        assert(memory.attached && !memory.stream);
        memory.produced=memory.consumed=0;
        memory.stream=++starts;
    }else{
        assert(op==ShengAudioStopOutput);
        memory.stream=0;
        ++stops;
    }
    return KERN_SUCCESS;
}
#define IOConnectCallScalarMethod request
#include "HesDisplayAudio.c"
static OSStatus prop(UInt32 o,UInt32 sel,UInt32 scope,UInt32 *len,void *data){
    AudioObjectPropertyAddress a={sel,scope,kAudioObjectPropertyElementMain};
    return GetPropertyData(NULL,o,0,&a,0,NULL,64,len,data);
}
int main(void){
    UInt32 out[16]={},len=0;
    UInt32 glob=kAudioObjectPropertyScopeGlobal,op=kAudioServerPlugInIOOperationWriteMix;
    const UInt32 list=kAudioPlugInPropertyDeviceList;
    gHostTicksPerFrame=400;
    memory.magic=HesDpaMagic;gRing=&memory;gConnect=77;
    assert(!prop(kPlugIn,list,glob,&len,out) && !len);
    assert(StartIO(NULL,kDevice,1)!=0 && !starts);
    memory.attached=11;updateOutput();
    assert(!prop(kPlugIn,list,glob,&len,out) && len==4 && out[0]==kDevice);
    assert(!prop(kDevice,kAudioDevicePropertyTransportType,glob,&len,out) && out[0]==kAudioDeviceTransportTypeDisplayPort);
    assert(!prop(kDevice,kAudioDevicePropertyStreams,kAudioObjectPropertyScopeInput,&len,out) && !len);
    assert(!prop(kDevice,kAudioDevicePropertyStreams,kAudioObjectPropertyScopeOutput,&len,out) && len==4 && out[0]==kOutStream);
    assert(!prop(kDevice,kAudioDevicePropertyPreferredChannelsForStereo,glob,&len,out) && len==8 && out[0]==1 && out[1]==2);
    AudioStreamBasicDescription f={0};
    assert(!prop(kOutStream,kAudioStreamPropertyVirtualFormat,glob,&len,&f));
    assert(f.mSampleRate==48000 && f.mChannelsPerFrame==2 && f.mBytesPerFrame==8);
    assert(!StartIO(NULL,kDevice,1) && !StartIO(NULL,kDevice,2) && starts==1);
    Boolean will=true,place=false;
    assert(!WillDoIOOperation(NULL,kDevice,0,kAudioServerPlugInIOOperationReadInput,&will,&place) && !will);
    assert(!WillDoIOOperation(NULL,kDevice,0,op,&will,&place) && will);
    Float32 v[]={0.5f,-0.5f,0.f,NAN,2.f,-2.f};
    gOutVolume=1.0f;
    memory.produced=memory.consumed=HesDpaFrames-1;
    assert(!DoIOOperation(NULL,kDevice,kOutStream,0,op,3,NULL,v,NULL));
    assert(memory.produced==HesDpaFrames+2 && memory.pcm[HesDpaFrames-1][0]==16384 &&
           memory.pcm[HesDpaFrames-1][1]==-16384 && !memory.pcm[0][0] && !memory.pcm[0][1] &&
           memory.pcm[1][0]==32767 && memory.pcm[1][1]==-32768);
    assert(!StopIO(NULL,kDevice,2) && !stops);
    // A mode-only retrain gets a new stream on the same connector.
    memory.attached=12;memory.stream=0;
    assert(DoIOOperation(NULL,kDevice,kOutStream,0,op,3,NULL,v,NULL)!=0);
    updateOutput();
    assert(starts==2 && stops==1 && gStream==2 && memory.produced==0);
    assert(!StopIO(NULL,kDevice,1) && stops==2);
    assert(!StartIO(NULL,kDevice,7) && starts==3);
    // A disconnect/reconnect collapsed into one push must not play audio
    // on the new display until a fresh StartIO arrives.
    memory.attached=0x1000d;memory.stream=0;updateOutput();
    assert(!gIoUsers && !gStream && starts==3 && stops==3);
    assert(!StartIO(NULL,kDevice,8) && starts==4);
    Float64 frame=0;
    UInt64 host=0,seed=0;
    assert(!GetZeroTimeStamp(NULL,kDevice,8,&frame,&host,&seed) && !(seed&1) && host);
    ++gSeed;
    assert(GetZeroTimeStamp(NULL,kDevice,8,&frame,&host,&seed)==kAudioHardwareNotRunningError);
    ++gSeed;
    memory.stream=0;updateOutput();
    assert(starts==5 && gIoUsers==1 && gStream==5);
    updateOutput();assert(starts==5);
    memory.stream=0;updateOutput(); // persistent failure must not loop
    assert(starts==5 && !gIoUsers && !gStream);
    assert(!StartIO(NULL,kDevice,9) && starts==6);
    memory.attached=0;updateOutput();
    assert(!prop(kPlugIn,list,glob,&len,out) && !len);
    assert(!prop(kDevice,kAudioDevicePropertyDeviceIsAlive,glob,&len,out) && !out[0]);
    assert(!gStream && !gIoUsers);
    puts("HES CoreAudio DP hot plug, stereo output only, two clients, clipping, wrap and stale monitor OK");
}
