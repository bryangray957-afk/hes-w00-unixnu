// Single writer. Bound an entire transfer, including the trailing bytes
// after CTS stalled, while continuing to service RX on the live bridge.
bool uartTxBytes(uintptr_t port,const uint8_t *buf,uint32_t len,BtCtx *live=nullptr){
    if(!len)return true;
    if(!buf || len>hes::BtBatch::limit+hes::BtBatch::maxCommand)return false;
    if(rd32(port,0x40)&1u){native_bt_stats[12]=5;return false;}
    const auto failTx=[&](unsigned why){
        const bool idle=hes::btQuiesce([&](unsigned off){return rd32(port,off);},
            [&](unsigned off,unsigned v){wr32(port,off,v);},
            [](unsigned us){IODelay(us);},false);
        if(idle)wr32(port,kGeniMIrqClr,0xffffffffu);
        native_bt_stats[12]=idle?why:6u;
        return false;
    };
    const uint64_t baud=live && live->activeBaud?live->activeBaud:115200;
    const uint64_t end=nowMs()+200+(uint64_t(len)*10000+baud-1)/baud;
    wr32(port,kGeniMIrqClr,0xffffffffu);
    wr32(port,kUartTxTransLen,len);
    wr32(port,kGeniMCmd0,1u<<27);
    unsigned written=0,paused=0;
    for(;;){
        if(live && (rd32(port,kGeniRxFifoSt)&0x01ffffffu))uartRxDrainToRing(live);
        const uint32_t irq=rd32(port,kGeniMIrqSt);
        if(irq&0x3fu){
            if((irq&0x3fu)!=1 || written!=len)return failTx(4);
            wr32(port,kGeniMIrqClr,irq&0x3fu);
            native_bt_stats[6]+=len;
            return true;
        }
        if(nowMs()>=end)return failTx(written==len?2:1);
        if(written<len){
            const unsigned used=rd32(port,kGeniTxFifoSt)&0x0fffffffu;
            if(used<14u){
                // This thread is the only producer. Room cannot decrease
                // independently while we fill the available FIFO entries.
                for(unsigned i=used;i<14u && written<len;++i)wr32(port,kGeniTxFifo,buf[written++]);
                paused=0;
                continue;
            }
        }
        // At 3.2 Mbaud a 14-byte FIFO takes ~44 us. Long stalls should
        // yield the CPU. Auto-RTS and the software ring still protect RX.
        if(live && ++paused>=256)IOSleep(1);
        else IODelay(1);
    }
}
