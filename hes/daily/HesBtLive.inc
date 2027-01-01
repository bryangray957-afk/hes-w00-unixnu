// A partial FIFO transaction cannot be replayed without duplicating
// bytes on the wire. Feed statistics only after a complete UART send.
static bool btWriteFramed(BtCtx *b,const uint8_t *data,unsigned len,unsigned &sent){
    if(!len)return true;
    if(!uartTxBytes(b->se.va,data,len,b))return false;
    btH4Feed(b->le.txH4,b->le,false,data,len);
    sent=len;
    return true;
}
bool btTxSendFramed(BtCtx *b,const uint8_t *data,unsigned len,unsigned epoch,unsigned &sent){
    auto &le=b->le;
    auto &f=le.txFramer;
    auto &a=observedBt.address;
    sent=0;
    if(a.deferred)return false;
    if(epoch!=f.session){
        f.reset(epoch);
        le.txH4={};
    }
    bool insert=false;
    if(!f.feed(epoch,data,len,[&](uint8_t *cmd,unsigned size){
        observedBt.inquiryMask(cmd,size);
        if(le.fastInterval)btLeRewriteTxCmd(le,cmd,size);
        // CEytWe: the helper may only precede a scan at byte zero of
        // the assembled batch. Never splice a private transaction into
        // a live stream of guest commands, ACL, SCO or ISO packets.
        if(!f.length)insert=a.needs(cmd,size);
    }))return false;
    if(insert){
        uint8_t cmd[10]={1,5,0x20,6};
        // One-use fallback for the scan race only. Never persist or log
        // the temporary address. A subsequent OS address always wins.
        if(hes::BtScanAddress::temporary(cmd+4,b->bdaddr,read_random)){
            a.begin(epoch,nowMs());
            const bool ok=uartTxBytes(b->se.va,cmd,sizeof cmd,b);
            if(ok){
                // Already a complete, private command. Do not leave the
                // temporary address in the host packet parser's scratch.
                observedBt.tx(cmd+1,sizeof cmd-1,nowMs());
                sent+=sizeof cmd;
            }
            for(volatile uint8_t &v:cmd)v=0;
            return ok;
        }
    }
    return btWriteFramed(b,f.bytes,f.length,sent);
}
// Never wait in the UART/TTY callbacks. Keep draining the ordinary RX
// path, including ACL and inquiry traffic, until the controller returns
// command credit. There is at most one deferred batch; no extra queue.
static bool btTxResume(BtCtx *b,unsigned &sent){
    auto &a=observedBt.address;
    auto &f=b->le.txFramer;
    sent=0;
    if(!a.deferred)return true;
    if(a.pending || !a.credit){
        if(nowMs()<a.deadline)return true;
        ++a.aborted;
        return false; // no uncertain command replays
    }
    a.deferred=false;
    if(a.discard || f.session!=a.epoch || !hes_bt_epoch_active(a.epoch)){
        ++a.aborted;
        f.reset(0);
        return true;
    }
    // Forward the original enable even on a definitive address rejection.
    // Its real success or error must be delivered by Hamilton itself.
    return f.length && btWriteFramed(b,f.bytes,f.length,sent);
}
