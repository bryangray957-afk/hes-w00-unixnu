#pragma once

// Included only in the diagnostic build. IOHIDFamily owns the registry
// objects and the ring. Use the published DebugState dictionary exclusively.
namespace hes {
struct HidQueue {
    enum State : unsigned {
        Waiting, NoSink, NoService, Closed, NoOpenClient, Ambiguous,
        Unstable, NoDebug, NoQueue, Ready, WorkerFailed
    };
    unsigned serial=0,generation=0;
    uint64_t serviceId=0,clientId=0;
    State prior=Waiting;
    unsigned version=0,words[7]{};

    static bool number(OSDictionary *d,const char *key,unsigned &v,bool optional=false){
        auto obj=d->getObject(key);
        if(!obj)return optional;
        auto n=OSDynamicCast(OSNumber,obj);
        if(!n || n->unsigned64BitValue()>0xffffffffu)return false;
        v=n->unsigned32BitValue();
        return true;
    }
    static State decode(OSDictionary *d,unsigned *out){
        if(!d)return NoDebug;
        auto q=OSDynamicCast(OSDictionary,d->getObject("EventQueue"));
        if(!q)return NoQueue;
        // The driver's zero counts are omitted. Never guess if its other
        // properties indicate an event but the corresponding count is absent.
        if(!number(d,"EnqueueEventCount",out[0],!d->getObject("LastEventTime")) ||
           !number(d,"DroppedEventCount",out[1],!d->getObject("LastDroppedEventTime")) ||
           !number(q,"head",out[2]) || !number(q,"tail",out[3]) ||
           !number(q,"NotificationCount",out[4]) || out[1]>out[0])return Unstable;
        return Ready;
    }
    static State debug(IOService *client,unsigned *out){
        OSObject *obj=client->copyProperty("DebugState");
        if(!obj)return NoDebug;
        OSSerialize *buffer=OSSerialize::withCapacity(2048);
        OSObject *decoded=nullptr;
        if(buffer && obj->serialize(buffer) && buffer->getLength()<=4096)
            decoded=OSUnserializeXML(buffer->text(),buffer->getLength(),nullptr);
        auto state=decode(OSDynamicCast(OSDictionary,decoded),out);
        OSSafeReleaseNULL(decoded);
        OSSafeReleaseNULL(buffer);
        obj->release();
        return state;
    }

    // Return one retained service or open client. Multiple matches cannot
    // be compared reliably across observations. Bound total traversal too.
    static bool find(IOService *root,unsigned depth,bool clients,unsigned &budget,
                     IOService *&result,bool &multiple){
        OSIterator *it=root->getChildIterator(gIOServicePlane);
        if(!it)return false;
        bool ok=true;
        while(auto obj=it->getNextObject()){
            if(!budget){ok=false;break;}
            --budget;
            auto child=OSDynamicCast(IOService,obj);
            if(!child || child->isInactive())continue;
            if(clients){
                if(!child->metaCast("IOHIDEventServiceUserClient") || !root->isOpen(child))continue;
            }else if(!child->metaCast("IOHIDEventService") && !child->metaCast("IOHIDEventDriver")){
                if(depth>1 && !find(child,depth-1,false,budget,result,multiple)){ok=false;break;}
                continue;
            }
            if(result){multiple=true;break;}
            result=child;
            result->retain();
        }
        ok=ok && it->isValid();
        it->release();
        return ok;
    }
    static State inspect(IOService *root,uint64_t &sid,uint64_t &cid,unsigned *out,
                         bool *eventDriver=nullptr){
        if(eventDriver)*eventDriver=false;
        if(!root || root->isInactive())return NoSink;
        unsigned budget=64;
        bool multiple=false;
        IOService *service=nullptr,*client=nullptr;
        State state=Unstable;
        if(find(root,4,false,budget,service,multiple)){
            if(multiple)state=Ambiguous;
            else if(!service)state=NoService;
            else {
                sid=service->getRegistryEntryID();
                if(!service->isOpen())state=Closed;
                else if(find(service,1,true,budget,client,multiple)){
                    if(multiple)state=Ambiguous;
                    else if(!client)state=NoOpenClient;
                    else {
                        cid=client->getRegistryEntryID();
                        state=debug(client,out);
                        if(eventDriver)*eventDriver=!!service->metaCast("IOHIDEventDriver");
                        if(!sid || !cid || root->isInactive() || service->isInactive() ||
                           client->isInactive() || !service->isOpen(client))state=Unstable;
                    }
                }
            }
        }
        OSSafeReleaseNULL(client);
        OSSafeReleaseNULL(service);
        return state;
    }
    // One writer. A short-lived disconnect or malformed sample between
    // USB reads still starts a fresh generation. Never publish registry IDs.
    void publish(State state,uint64_t sid,uint64_t cid,const unsigned *values){
        bool reset=false;
        if(state==Ready && prior==Ready){
            // A reset can be invisible by the next USB poll. Ring offsets
            // wrap normally, so check only attempts, drops and notifications.
            reset=values[0]<__atomic_load_n(words+2,__ATOMIC_RELAXED) ||
                  values[1]<__atomic_load_n(words+3,__ATOMIC_RELAXED) ||
                  values[4]<__atomic_load_n(words+6,__ATOMIC_RELAXED);
        }
        if(reset || !generation || state!=prior || sid!=serviceId || cid!=clientId){
            generation=(generation%0xffffffu)+1;
            serviceId=sid;clientId=cid;prior=state;
        }
        __atomic_add_fetch(&version,1u,__ATOMIC_SEQ_CST);
        __atomic_store_n(words,++serial,__ATOMIC_SEQ_CST);
        __atomic_store_n(words+1,(generation<<8)|unsigned(state),__ATOMIC_SEQ_CST);
        for(unsigned i=0;i<5;++i)
            __atomic_store_n(words+2+i,state==Ready?values[i]:0u,__ATOMIC_SEQ_CST);
        __atomic_add_fetch(&version,1u,__ATOMIC_SEQ_CST);
    }
    bool snapshot(unsigned *out)const{
        unsigned before=__atomic_load_n(&version,__ATOMIC_SEQ_CST);
        if(before&1)return false;
        unsigned copy[7];
        for(unsigned i=0;i<7;++i)copy[i]=__atomic_load_n(words+i,__ATOMIC_SEQ_CST);
        if(before!=__atomic_load_n(&version,__ATOMIC_SEQ_CST))return false;
        for(unsigned i=0;i<7;++i)out[i]=copy[i];
        return true;
    }
};
}
