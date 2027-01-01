// Only the HCI baud command applies to Hamilton. The WCN786x peripheral
// download protocol belongs to a different controller. Confirm the new
// rate with a complete version reply before the first TLV segment.
// Match complete events by opcode. Reset and an unsolicited event can
// share a FIFO read, or the completion can span more than one read.
static bool hesHciReset(uintptr_t port,unsigned timeout){
    const uint8_t reset[]={1,3,0x0c,0};
    hes::ControllerReply reply{};
    if(!uartTxBytes(port,reset,sizeof reset))return false;
    uint8_t bytes[72];
    const uint64_t limit=nowMs()+timeout;
    do{
        const unsigned n=uartRxDrain(port,bytes,sizeof bytes);
        if(n)reply.feed(bytes,n,0x0c03,7);
        else IODelay(75);
    }while(!reply.complete && !reply.fault && nowMs()<limit);
    return reply.complete && !reply.fault;
}
static bool hesHciVersion(uintptr_t port){
    const uint8_t version[]={1,0,0xfc,1,0x19};
    uint8_t bytes[72];
    hes::HamiltonEvents events{};
    if(!uartTxBytes(port,version,sizeof version))return false;
    const uint64_t end=nowMs()+400;
    while(nowMs()<end){
        unsigned n=uartRxDrain(port,bytes,sizeof bytes);
        events.feed(bytes,n,0x19);
        if(events.fault)return false;
        if(events.accepted)return true;
        if(!n)IODelay(75);
    }
    return false;
}
bool switchBaud3200000(BtCtx *b){
    const uint8_t command[]={1,0x48,0xfc,1,kQcaBaud3200000};
    uintptr_t port=b->se.va;
    (void)uartRxDiscardMs(port,2);
    wr32(port,kGeniManualRfr,(1u<<31)|(1u<<1));
    bool ok=uartTxBytes(port,command,sizeof command);
    if(ok){
        IOSleep(1);
        ok=seSetBaud(b,3200000u);
    }
    wr32(port,kGeniManualRfr,0u);
    if(!ok)return false;
    // qbt_linux allows 100 ms for the speed event and 5 ms to settle.
    // Keep RX drained even if the interrupt arrives after a partial event.
    (void)uartRxDiscardMs(port,100);
    IOSleep(5);
    wr32(port,kGeniTxCfg,0u);
    if(hesHciVersion(port))return true;
    // A lost read-only version reply doesn't mean FC48 failed. Keep
    // both UARTs at the newly selected speed and never replay FC48.
    (void)uartRxDiscardMs(port,10);
    return hesHciVersion(port);
}
