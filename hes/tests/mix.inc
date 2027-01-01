    // Construct the same shared timeline as the kernel, with a period
    // straddling the end of the 65536-frame ring. Synthetic samples only.
    extern void testOutput(ShengAudioControl *,int16_t *,unsigned,int);
    static int16_t samples[SHENG_AUDIO_RING_FRAMES*2];
    static Float32 input[SHENG_AUDIO_PERIOD_FRAMES*2];
    gOut=samples;
    gControl->out_anchor_host=mach_absolute_time();
    gHostTicksPerFrame=500.0;
    Boolean will=true,place=false;
    assert(!WillDoIOOperation(NULL,kDevice,0,kAudioServerPlugInIOOperationReadInput,&will,&place) && !will);
    assert(!WillDoIOOperation(NULL,kDevice,0,kAudioServerPlugInIOOperationWriteMix,&will,&place) && will && place);
    AudioObjectPropertyAddress readStream={kAudioDevicePropertyStreams,kAudioObjectPropertyScopeInput,0};
    AudioObjectID list[5];
    assert(!propertyData(kDevice,&readStream,0,NULL,sizeof list,&written,list) && !written);
    readStream.mScope=kAudioObjectPropertyScopeOutput;
    assert(!propertyData(kDevice,&readStream,0,NULL,sizeof list,&written,list) && written==4 && list[0]==kOutStream);
    // One impulse followed by zeros. The speaker filter deliberately removes DC.
    input[0]=0.5f;input[1]=-0.5f;
    for(unsigned n=136;n<536;n++){
        AudioServerPlugInIOCycleInfo cycle={0};
        cycle.mOutputTime.mSampleTime=n*SHENG_AUDIO_PERIOD_FRAMES;
        assert(!DoIOOperation(NULL,kDevice,kOutStream,3,kAudioServerPlugInIOOperationWriteMix,
                              SHENG_AUDIO_PERIOD_FRAMES,&cycle,input,NULL));
        // A mute after mixing must silence even queued samples.
        if(n%7==0)gControl->state|=kShengAudioOutputMuted;
        else gControl->state&=~kShengAudioOutputMuted;
        testOutput(gControl,gOut,n,n%7==0);
        const uint32_t before=gControl->late_drops;
        assert(!DoIOOperation(NULL,kDevice,kOutStream,3,kAudioServerPlugInIOOperationWriteMix,
                              SHENG_AUDIO_PERIOD_FRAMES,&cycle,input,NULL));
        assert(gControl->late_drops==before+SHENG_AUDIO_PERIOD_FRAMES);
    }
    for(unsigned i=0;i<SHENG_AUDIO_RING_FRAMES*2;i++)assert(!samples[i]);
    assert(!gConnect);
    puts("HES HAL to AudioReach, 400 stereo periods, ring wrap, mute, late writes, DMA tickets and no input stream OK");
