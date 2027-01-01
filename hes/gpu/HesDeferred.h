// SPDX-License-Identifier: MIT
#pragma once
#include "hwsched_render.h"

namespace HesSched {
// Serialized by the publication lock. Only the boot-lifetime native ring
// fence is retained. VM, IB and import references stay in the native Job.
struct Deferred {
    volatile uint32_t *page=nullptr;
    uint64_t start=0,deadline=0;
    uint32_t number=0,ts=0;
    bool failed=false;
    uint64_t lastFull=0,fullInterval=0;

    bool eligible(unsigned plan,unsigned next,volatile uint32_t *dst,
                  const Render &r,unsigned count,bool reset,unsigned trace) const {
        // A private scanout blit changes the VM. Returning to WindowServer
        // used to force a synchronous drain on every such frame. switchTo
        // has already drained and unregistered the old context. submit
        // still registers, checks and dispatches the new context synchronously.
        // Only retirement of the dispatched job can be deferred.
        const bool ready=r.active ? !reset :
            (r.stage==Render::switched && r.ts && r.events.eop==r.ts &&
             r.events.consumed==r.cursor);
        return !page && !failed && next && plan==next && dst && *dst==next-1 &&
               !trace && ready && r.events.retired==r.ts &&
               count && count<=4*inlineIBs;
    }
    void begin(volatile uint32_t *dst,unsigned issued,const Render &r,uint64_t now,uint64_t end,
               uint64_t interval=0) {
        page=dst; number=issued; ts=r.ts; start=now; deadline=end;
        lastFull=0; fullInterval=interval;
    }
    template<class Port>
    Result sample(AdrenoHfi &h,Port &p,Render &r,uint64_t now) {
        if(failed || !page || !number || r.ts!=ts || r.stage!=10 || *page!=number-1)
            return Invalid;
        // Like Baldur's memory fence probe, only infer *not done* here.
        // The HFI event queue and EOP are non-cacheable. An arriving
        // message (including a fault), an EOP change or the watchdog goes
        // straight to the full check. Never publish on a memory hint.
        if(lastFull && now-lastFull<fullInterval && now<deadline &&
           r.active && !h.poisoned && h.shared && !h.pending_header &&
           r.events.retired+1==ts && r.job.scratch[2]==ts-1){
            volatile uint32_t *q=h.shared+18;
            const uint32_t rd=q[10],wr=q[11];
            acquire();
            if(rd==wr && rd<1024 && !(rd&3))return Waiting;
        }
        lastFull=now;
        return finish(r.poll(h,p),now);
    }
    Result finish(Result rc,uint64_t now) {
        // A delayed callback may observe an already complete job. Only a
        // genuinely outstanding operation can time out.
        if(rc==Waiting && now>=deadline)rc=Timeout;
        if(rc==Ack) {
            __asm__ volatile("dsb sy" ::: "memory");
            *page=number;
            __asm__ volatile("dsb sy" ::: "memory");
            page=nullptr;
        } else if(rc!=Waiting)failed=true;
        return rc;
    }
};

// The submit lock protects every entry. Native jobs retain the VM and
// resources. Only numeric identities and the permanent fence page live here.
struct Pipeline {
    Render::Path path{};
    Deferred pending[Render::Path::limit-1]{};
    uint32_t permit=0;
    int owner=0;
    bool display=false;
    Deferred &posted(Deferred &head,const Render &r,unsigned count,bool follow) {
        if(!follow)path.count=0;
        const unsigned i=path.count++;
        path.starts[i]=(r.cursor+Render::size-Render::inlineWords(count))%Render::size;
        permit=0;
        return i?pending[i-1]:head;
    }
    void allow(const Deferred &d,unsigned number,int pid,bool ws) {
        permit=d.page && !d.failed && path.count && path.count<=Render::Path::limit &&
               number && number>=d.number && number-d.number==path.count-1?number:0;
        owner=pid; display=ws;
    }
    bool open(const Deferred &d,int pid,bool ws) const {
        return d.page && !d.failed && d.number && path.count && path.count<Render::Path::limit &&
               permit>=d.number && permit-d.number==path.count-1 &&
               pid>1 && owner==pid && ws==display;
    }
    bool canIssue(const Deferred &d,const Render &r,unsigned plan,unsigned number,
                  volatile uint32_t *dst,unsigned count,bool reset,unsigned trace) const {
        return open(d,owner,display) && r.ts>=d.ts && r.ts-d.ts==path.count-1 &&
               number && number==plan && permit+1==number && dst==d.page && *dst==d.number-1 &&
               !reset && !trace && count && !(count&3) && count<=4*inlineIBs &&
               r.canFollow(path);
    }
    template<class Port>
    Result sample(Deferred &d,AdrenoHfi &h,Port &p,Render &r,uint64_t now) {
        if(!d.page || d.failed || !d.number || *d.page!=d.number-1 || !d.ts ||
           path.count<2 || path.count>Render::Path::limit ||
           r.ts<d.ts || r.ts-d.ts!=path.count-1)return Invalid;
        for(unsigned i=1;i<path.count;++i){
            const auto &next=pending[i-1];
            if(next.failed || d.page!=next.page || !next.number ||
               next.number!=d.number+i || next.ts!=d.ts+i)return Invalid;
        }
        return d.finish(r.leading(h,p,path),now);
    }
    void advance(Deferred &d) {
        d=pending[0];
        for(unsigned i=1;i<path.count;++i){
            path.starts[i-1]=path.starts[i];
            if(i>1)pending[i-2]=pending[i-1];
        }
        pending[path.count-2]={};
        --path.count;
    }
};
}
