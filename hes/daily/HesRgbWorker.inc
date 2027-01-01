// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included inside the motion transport namespace. The QRTR service hook
// is shared. The RGB SUID, port, transactions and replies are independent.
hes::rgb::Controller lamps;
bool lampPort;
unsigned lampRoutes, lampResponses, lampMalformed;
unsigned blankLookups,lookupFaults,lastService,lastTransport;
unsigned rgbBlank;
int rgbPower;
void recvRgb(void *,QcomQrtr *,uint32_t local,uint32_t node,uint32_t remote,
             const uint8_t *data,uint32_t length){
    if(local<hes::rgb::port || local>hes::rgb::port+2)return;
    hes::rgb::Reply response{};
    if(!hes::rgb::decode(data,length,response)){
        __atomic_add_fetch(&lampMalformed,1u,__ATOMIC_RELAXED);
        return;
    }
    const auto now=millis();
    IOSimpleLockLock(motionGate);
    const bool match=state.online && state.node==node && state.port==remote;
    if(match){
        ++lampResponses;
        if(local==hes::rgb::endpoint(hes::rgb::Op::Lookup)){
            if(response.lookup && !response.txn && !response.registry &&
               hes::motion::same(response.src,hes::motion::lookup) && !hes::motion::valid(response.found))
                ++blankLookups;
            if(response.txn && response.txn==lamps.pending.txn && response.error){
                ++lookupFaults;
                lastService=response.result.service;
                lastTransport=response.result.transport;
            }
        }
        lamps.reply(response,now,local);
    }
    IOSimpleLockUnlock(motionGate);
    if(match)wakeMotion();
}
void handleRgb(){
    if(!lampPort)return;
    auto now=millis();
    IOSimpleLockLock(motionGate);
    const bool dark=__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)!=0;
    const unsigned node=state.node,remote=state.port,epoch=state.epoch;
    if(__atomic_exchange_n(&rgbBlank,0u,__ATOMIC_ACQ_REL))lamps.blank();
    const auto action=state.online?lamps.step(now,dark):hes::rgb::Action{};
    IOSimpleLockUnlock(motionGate);
    if(!action.txn)return;
    static hes::rgb::Packet packet;
    size_t n=packet.encode(action);
    IOSimpleLockLock(motionGate);
    bool live=state.online && state.epoch==epoch && action.txn==lamps.pending.txn;
    bool allowed=live && lamps.maySend(action,__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE) ||
                                             __atomic_load_n(&rgbBlank,__ATOMIC_ACQUIRE));
    IOSimpleLockUnlock(motionGate);
    if(!live)return;
    const unsigned local=hes::rgb::endpoint(action.op);
    if(!n || !allowed ||
       sheng_qrtr_send_data(local,node,remote,packet.wire,uint32_t(n))){
        hes::rgb::Reply fault{};
        fault.txn=action.txn;fault.error=true;
        IOSimpleLockLock(motionGate);
        if(epoch==state.epoch)lamps.reply(fault,now,local);
        IOSimpleLockUnlock(motionGate);
        wakeMotion();
    }
}
void tickRgb(unsigned second,bool dark){
    const auto now=millis();
    IOSimpleLockLock(motionGate);
    const bool wake=lampPort && state.online &&
        (lamps.expire(now,dark) || (!dark && lamps.retry(now)));
    const unsigned candidates=lamps.candidates.count,current=lamps.current;
    const auto stats=lamps.status(state.online,dark);
    const auto responses=lampResponses;
    const unsigned empty=blankLookups,errors=lookupFaults,svc=lastService,transport=lastTransport;
    IOSimpleLockUnlock(motionGate);
    if(wake)wakeMotion();
    if(second%30==4){
        char row[84];
        snprintf(row,sizeof row,"MARK DAILY RGBQUERY %u %u %u %u",empty,errors,transport,svc);
        hes_record(row);
        if(candidates>1){
            snprintf(row,sizeof row,"MARK DAILY RGBIDS %u %u %u",candidates,current,stats.confirmed);
            hes_record(row);
        }
    }
    if(second%30==3){
        char link[116];
        snprintf(link,sizeof link,"MARK DAILY RGBLINK %u %u %u %u %u %u %d %d %d",lampRoutes,
                 stats.registry,stats.registryRequests,stats.lookups,responses,
                 __atomic_load_n(&lampMalformed,__ATOMIC_RELAXED),
                 int(native_fastrpc_stats[0]),int(native_fastrpc_stats[1]),int(native_tftp_stats[0]));
        hes_record(link);
    }
    static unsigned ack,fail;
    if(second%30==22 || stats.acknowledged!=ack || stats.errors!=fail){
        ack=stats.acknowledged;fail=stats.errors;
        char line[94];
        snprintf(line,sizeof line,"MARK DAILY RGB %u %u %u %u %u %u %u",
            stats.online,stats.found,stats.available,stats.confirmed,stats.pending,ack,fail);
        hes_record(line);
    }
}
