// SPDX-License-Identifier: BSD-2-Clause-Patent
// Appended to the Sheng AudioReach serializer. HES .117 DISPLAY_PORT-RX-0,
// Qualcomm DISPLAY_PORT_SINK and DISPLAY_PORT_INTF_CFG. Stereo LPCM,
// channel allocation 0, SST stream 0, DPTX 0. No I2S pin or PRM changes.
uint32_t hes_dpa_open(uint8_t *p,uint32_t cap,uint32_t token,int stream){
    if(!p || !token || cap<GPR_HEADER_BYTES)return 0;
    static const Sg dev={HesDpaDevice,PERF_LOW_LATENCY,DIR_TX,SCENARIO_PLAYBACK};
    static const Container hw={HesDpaDevice,POS_STREAM};
    static const Module endpoint={0x07001069u,HesDpaSink,1,0};
    if(!stream)return graph_open(p,cap,HesDpaPort,token,&dev,&hw,&endpoint,1,0,0);
    static const Sg play={HesDpaPlayback,PERF_LOW_LATENCY,DIR_RX,SCENARIO_PLAYBACK};
    static const Container sw={HesDpaPlayback,POS_STREAM};
    static const Module modules[]={{AR_MOD_WR_SHMEM,HesDpaShmem,0,1},
        {AR_MOD_PCM_DEC,HesDpaDec,1,1},{AR_MOD_PCM_CNV,HesDpaCnv,1,1}};
    static const Link links[]={{HesDpaShmem,HesDpaDec},{HesDpaDec,HesDpaCnv},{HesDpaCnv,HesDpaSink}};
    return graph_open(p,cap,HesDpaPort,token,&play,&sw,modules,3,links,3);
}
uint32_t hes_dpa_config(uint8_t *p,uint32_t cap,uint32_t token){
    if(!p || !token || cap<GPR_HEADER_BYTES)return 0;
    W w;
    begin(&w,p,cap,HesDpaPort,AR_APM_IID,token,AR_OP_SET_CFG);
    uint32_t cmd=cmd_payload_start(&w);
    const ArFormat fmt={48000,24,2};
    hw_ep_mf(&w,HesDpaSink,&fmt);
    frame_size_factor(&w,HesDpaSink);
    const uint32_t at=param_begin(&w,HesDpaSink,0x08001154u);
    put32(&w,0);put32(&w,0);put32(&w,0);
    param_end(&w,at);
    cmd_payload_end(&w,cmd);
    return finish(&w);
}
