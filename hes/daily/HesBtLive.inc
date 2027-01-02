// A partial FIFO transaction cannot be replayed without duplicating
// bytes on the wire. Feed statistics only after a complete UART send.
static bool btWriteFramed(BtCtx *b,const uint8_t *data,unsigned len,unsigned &sent){
    if(!len)return true;
    if(!uartTxBytes(b->se.va,data,len,b))return false;
    btH4Feed(b->le.txH4,b->le,false,data,len);
    sent+=len;
    return true;
}
static bool btSendScan(BtCtx *b,unsigned epoch,unsigned &sent){
    auto &a=observedBt.address;
    auto &f=b->le.txFramer;
    if(!hes_bt_epoch_active(epoch)){++a.aborted;f.reset(0);return true;}
    if(f.length<4 || f.bytes[0]!=1 || f.length<4u+f.bytes[3])return false;
    if(a.needs(f.bytes,4u+f.bytes[3])){
        uint8_t cmd[10]={1,5,0x20,6};
        // A failed generator must not leak a candidate address either.
        const bool valid=hes::BtScanAddress::temporary(cmd+4,b->bdaddr,read_random);
        bool ok=true;
        if(valid){
            a.begin(epoch,nowMs());
            ok=uartTxBytes(b->se.va,cmd,sizeof cmd,b);
            if(ok){
                observedBt.tx(cmd+1,sizeof cmd-1,nowMs());
                sent+=sizeof cmd;
            }
        }
        for(volatile uint8_t &v:cmd)v=0;
        if(valid)return ok;
    }
    return btWriteFramed(b,f.bytes,f.length,sent);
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
    unsigned split=sizeof(f.bytes),config=a.waitingParams?a.waitingParams:a.configured;
    unsigned type=a.waitingParams?a.requested:a.own;
    bool allow=a.ready && !a.guestSet && !a.localTried;
    if(!f.feed(epoch,data,len,[&](uint8_t *cmd,unsigned size){
        if(cmd[1]==0x0b && cmd[2]==0x20 && hes_bt_epoch_active(epoch))
            observedBt.focus(cmd,size,nowMs());
        if(le.fastInterval)btLeRewriteTxCmd(le,cmd,size);
        if(!allow || split<sizeof(f.bytes))return;
        const unsigned op=cmd[1]|(unsigned(cmd[2])<<8);
        if(op==0x200b && size==11){type=cmd[9];config=op;}
        else if(op==0x2041 && size>=12){type=cmd[4];config=op;}
        else if((type==1 || type==3) && hes::BtScanAddress::enables(cmd,size,config))
            split=f.length;
        // Do not insert across resets or unrelated guest commands.
        // 0x0c35 is exempt from credits. Data is never parsed as HCI.
        else if(op!=0x0c35 && op!=0x2005)allow=false;
    }))return false;
    if(split>=f.length)return btWriteFramed(b,f.bytes,f.length,sent);
    if(split){
        if(!btWriteFramed(b,f.bytes,split,sent))return false;
        f.length-=split;
        memmove(f.bytes,f.bytes+split,f.length);
    }
    if(a.waitingParams || a.guestPending || !a.credit){
        a.deferred=a.awaitSetup=true;a.discard=false;
        a.epoch=epoch;a.deadline=nowMs()+1500;
        return true;
    }
    return btSendScan(b,epoch,sent);
}
// Never wait in the UART/TTY callbacks. Keep draining the ordinary RX
// path, including ACL and inquiry traffic, until the controller returns
// command credit. There is at most one deferred batch; no extra queue.
static bool btTxResume(BtCtx *b,unsigned &sent){
    auto &a=observedBt.address;
    auto &f=b->le.txFramer;
    sent=0;
    if(!a.deferred)return true;
    // A closed epoch cannot use a command credit. Drain its private ACK
    // first, including a zero-credit ACK, then discard its unsent scan.
    // Do not let a late reply become a new client's Set Random Address.
    if(a.discard || f.session!=a.epoch || !hes_bt_epoch_active(a.epoch)){
        a.discard=true;
        f.reset(0);
        if(!a.pending){
            a.deferred=a.awaitSetup=false;
            ++a.aborted;
            return true;
        }
    }
    if(a.pending || !a.credit || (a.awaitSetup && (a.waitingParams || a.guestPending))){
        if(nowMs()<a.deadline)return true;
        // controllerDown accounts for the abandoned batch exactly once.
        return false; // no uncertain command replays
    }
    a.deferred=false;
    if(a.awaitSetup){
        a.awaitSetup=false;
        return btSendScan(b,a.epoch,sent);
    }
    // Forward the original enable even on a definitive address rejection.
    // Its real success or error must be delivered by Hamilton itself.
    return f.length && btWriteFramed(b,f.bytes,f.length,sent);
}
