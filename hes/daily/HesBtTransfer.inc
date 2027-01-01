bool sendTlvBlob(uintptr_t seVa,const uint8_t *data,uint32_t totalLen,bool nvm,
                 uint32_t &segsOut,uint8_t &lastStatus){
    constexpr uint32_t maxSeg=243;
    uint8_t cmd[6+maxSeg]={1,0,0xfc,0,0x1e,0},rx[64];
    hes::HamiltonEvents events{};
    segsOut=0;lastStatus=0xff;
    if(!hes::hamiltonTlv(data,totalLen,nvm))return false;
    native_bt_stats[3]=nvm?11:10;
    auto drain=[&](){
        unsigned n=uartRxDrain(seVa,rx,sizeof rx);
        events.feed(rx,n,0x1e);
        native_bt_stats[10]=events.progress;
        lastStatus=events.lastStatus;
        native_bt_stats[11]=lastStatus;
        return n;
    };
    for(unsigned off=0;off<totalLen;){
        const unsigned n=totalLen-off>maxSeg?maxSeg:totalLen-off;
        const bool last=off+n==totalLen;
        cmd[3]=uint8_t(n+2);cmd[5]=uint8_t(n);
        memcpy(cmd+6,data+off,n);
        if(last && !nvm){
            IOSleep(2);
            drain();
        }
        if(events.fault)return false;
        events.accepted=false;
        if(!uartTxBytes(seVa,cmd,n+6))return false;
        native_bt_stats[nvm?9:8]=++segsOut;
        if(nvm || last){
            const uint64_t until=nowMs()+(last?2000:500);
            do {
                if(!drain())IODelay(75);
                if(events.fault)return false;
            }while(!events.accepted && nowMs()<until);
            if(!events.accepted){native_bt_stats[12]=3;return false;}
        }else{
            drain();
            if(!(segsOut%32))IOSleep(1);
        }
        off+=n;
    }
    return events.accepted && !events.fault;
}
