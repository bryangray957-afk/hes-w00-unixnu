#pragma once
#include "HesMotionWire.h"

namespace hes { namespace motion {
struct Action {
    Op op;
    uint16_t txn;
    unsigned us;
    QshSuid id;
};
// One QMI client port per sensor. All state transitions execute under a
// single short lock. Packet IO and HID publication run outside the lock.
struct Channel {
    QshSuid id,replacement;
    unsigned requested,active,tries,errors,received,skipped,retries;
    uint64_t next,probeEnd,last,retryAt,manualEnd;
    Sample latest;
    uint16_t sequence,waiting;
    Op pending;
    bool probed,dirty,usable,blocked,replacing,published;
    void reset(){
        // A stale completion must not match a restarted service's first TX.
        uint16_t serial=sequence;
        unsigned demand=requested,rx=received,drops=skipped,err=errors;
        *this={};
        sequence=serial;requested=demand;received=rx;skipped=drops;errors=err;
    }
    void defer(uint64_t now){
        blocked=true;
        if(!retryAt && retries<3){
            retryAt=now+(retries==0?4000:retries==1?15000:60000);
            ++retries;
        }
    }
    // The existing service tick or a real screen wake rearms discovery.
    // Never issue a second configuration while STOP is unacknowledged.
    bool rearm(uint64_t now,bool dark,bool wake){
        if(dark || active || !blocked || pending==Op::Stop ||
           (!wake && (!retryAt || now<retryAt)))return false;
        const unsigned attempts=wake?0:retries;
        reset();retries=attempts;
        return true;
    }
    // A foreground, bounded test never changes an application's interval.
    void test(uint64_t now){
        if(requested || replacing || pending==Op::Stop)return;
        if(!active && blocked)reset();
        manualEnd=now+3500;
    }
    bool change(unsigned us){
        us=interval(us);
        if(us==requested && !blocked)return false;
        requested=us;
        blocked=false;retryAt=0;retries=0;
        if(!valid(id)){pending=Op::None;waiting=0;}
        if(pending==Op::None){tries=0;next=0;}
        return true;
    }
    void reply(const Message& m,uint64_t now){
        if(m.response){
            if(m.response!=waiting || !waiting)return;
            waiting=0;
            if(m.fault){
                errors++;
                next=now+300;
            }else if(pending==Op::Stop){
                active=0;tries=0;next=0;pending=Op::None;dirty=false;
                if(replacing){
                    const auto candidate=replacement;
                    reset();id=candidate;
                }
            }
            // A successful cfg reply does not prove a sensor is running.
            // Wait for data before publishing a new IOHIDDevice.
            return;
        }
        if(valid(m.found) && same(m.src,lookup)){
            if(same(id,m.found))return;
            if(active || pending==Op::Stop){
                replacement=m.found;replacing=true;
                return;
            }
            id=m.found;
            waiting=0;tries=0;next=0;active=0;probeEnd=0;last=0;
            retryAt=0;probed=false;dirty=false;usable=false;blocked=false;published=false;pending=Op::None;
            return;
        }
        if(m.fault && same(m.src,id) && active && pending!=Op::Stop){
            // The asynchronous error carries no transaction. It can follow
            // a successful restart. Let the no-data deadline decide.
            ++errors;return;
        }
        if(!m.ready || !same(m.src,id) || !active || pending==Op::Stop)return;
        if(dirty)skipped++;
        latest=m.sample;
        usable=dirty=probed=true;
        received++;
        last=now;probeEnd=retryAt=0;blocked=false;
        next=0;tries=0;waiting=0;pending=Op::None;
    }
    Action send(Op op,unsigned us,uint64_t now){
        if(!++sequence)++sequence;
        waiting=sequence;
        if(pending!=op)tries=0;
        pending=op;
        tries++;
        if(op==Op::Lookup && tries==5)defer(now);
        next=now+(op==Op::Lookup?1500:450);
        return {op,waiting,us,id};
    }
    Action step(uint64_t now,bool dark){
        if(dark || now>=manualEnd || requested)manualEnd=0;
        if(!valid(id)){
            if(now<next || tries>=5 || dark)return {};
            return send(Op::Lookup,0,now);
        }
        if(dark || requested || replacing || pending==Op::Stop)probeEnd=0;
        else if(!probed && !probeEnd && !blocked)probeEnd=now+1250;
        if(probeEnd && now>=probeEnd && !probed && !requested){
            probeEnd=0;++errors;defer(now);
        }
        unsigned want=dark || blocked || replacing ? 0 : requested ? requested : (probed && !manualEnd) ? 0 : 50000;
        // During sleep or on release, revoke even a configuration whose
        // response was lost. Failure must never imply that hardware stopped.
        if(active && (!want || active!=want || pending==Op::Stop)){
            if(pending==Op::Stop && now<next)return {};
            if(pending==Op::Stop && tries>=3){
                if(tries==3){errors++;next=now+30000;tries++;return {};}
                tries=0;
            }
            return send(Op::Stop,0,now);
        }
        if(!want || now<next)return {};
        if(active && pending==Op::None && now-last<1200)return {};
        if(tries>=3){
            errors++;defer(now);
            return active?send(Op::Stop,0,now):Action{};
        }
        active=want;
        return send(Op::Start,want,now);
    }
    // Publication can fail under resource pressure, or the screen can
    // sleep between take() and delivery. Require a fresh sample on retry.
    void delivered(bool ok,uint64_t now){
        if(ok){published=true;retries=0;retryAt=0;}
        else if(!published && !requested){probed=false;defer(now);}
    }
    bool take(bool dark,Sample& out){
        if(!dirty)return false;
        dirty=false;
        if(dark && !published)probed=false;
        if(dark || !active || !usable || replacing)return false;
        out=latest;
        return true;
    }
};
struct Group {
    Channel ch[Count];
    uint32_t node,port,instance,epoch;
    bool online;
    bool link(unsigned n,unsigned p,unsigned inst,bool add){
        if(add){
            if(!p || p==~0u || n==~0u || (online && node==n && port==p && instance==inst))return false;
            if(online && node!=n)return false;
        }else if(!online || node!=n || port!=p || instance!=inst)return false;
        node=n;port=p;instance=inst;online=add;epoch++;
        for(auto& c:ch)c.reset();
        return true;
    }
    bool rx(unsigned kind,unsigned n,unsigned p,const Message &m,uint64_t now){
        if(kind>=Count || !online || node!=n || port!=p)return false;
        ch[kind].reply(m,now);
        return true;
    }
};
}}
