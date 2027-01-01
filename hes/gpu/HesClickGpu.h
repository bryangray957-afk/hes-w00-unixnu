// SPDX-License-Identifier: MIT
#pragma once

// The single HWSCHED writer publishes host bounds, not clock offsets.
// Posted .. retired is a superset of GPU execution. Its complement is
// time without any observed job in flight, even with overlapping submits.
// No driver lock, allocation or wait on the display thread.
struct HesClickGpu {
    static constexpr unsigned size=128;
    struct Row { uint64_t start,end,work; unsigned tag; } rows[size]{};
    unsigned serial=0,count=0;
    static uint64_t load(const uint64_t &v){return __atomic_load_n(&v,__ATOMIC_RELAXED);}
    static unsigned load(const unsigned &v){return __atomic_load_n(&v,__ATOMIC_RELAXED);}
    static void put(uint64_t &v,uint64_t n){__atomic_store_n(&v,n,__ATOMIC_RELAXED);}
    void begin(){__atomic_fetch_add(&serial,1u,__ATOMIC_ACQ_REL);}
    void finish(){__atomic_fetch_add(&serial,1u,__ATOMIC_RELEASE);}
    unsigned post(uint64_t now,unsigned level,bool desktop){
        begin();
        const unsigned index=load(count);
        auto &r=rows[index%size];
        put(r.start,now);put(r.end,0);put(r.work,0);
        const unsigned band=level==13?64u:level==14?4u:level==11?2u:level && level<=7?1u:8u;
        __atomic_store_n(&r.tag,desktop?band:0u,__ATOMIC_RELAXED);
        __atomic_store_n(&count,index+1,__ATOMIC_RELAXED);
        finish();
        return index;
    }
    void retire(unsigned index,uint64_t end,uint64_t queue,uint64_t run,bool calibrated){
        begin();
        auto &r=rows[index%size];
        put(r.work,(queue<<32)|run);
        if(!calibrated)__atomic_fetch_or(&r.tag,0x100u,__ATOMIC_RELAXED);
        put(r.end,end);
        finish();
    }
    static unsigned micros(uint64_t t){
        uint64_t ns=0;
        absolutetime_to_nanoseconds(t,&ns);
        return unsigned(ns/1000);
    }
    bool read(uint64_t from,uint64_t validation,uint64_t to,unsigned *out)const{
        if(from>validation || validation>to || from==to)return false;
        for(unsigned attempt=0;attempt<3;++attempt){
            const unsigned before=__atomic_load_n(&serial,__ATOMIC_ACQUIRE);
            if(before&1)continue;
            const unsigned n=load(count);
            uint64_t right=to,busy=0,prior=0;
            unsigned ws=0,app=0,flags=0;
            uint64_t queued=0,compositor=0,clients=0;
            bool complete=n && n<=size;
            for(unsigned i=0;i<size && i<n;++i){
                const auto &r=rows[(n-i-1)%size];
                const auto start=load(r.start),end=load(r.end);
                if(!start || (end && end<start)){complete=false;break;}
                // The retire parser accepts consecutive timestamps only.
                if(end && end<=from){complete=true;break;}
                if(start>=to)continue;
                const auto left=start>from?start:from;
                const auto stop=end && end<right?end:right;
                if(stop>left){
                    busy+=stop-left;
                    if(validation>left)prior+=(stop<validation?stop:validation)-left;
                }
                right=left;
                if(!end || end>to){flags|=0x20;continue;}
                const auto work=load(r.work);
                const auto tag=load(r.tag);
                const unsigned run=unsigned(work);
                if(start<from)flags|=0x10;
                if(!run)flags|=0x80;
                flags|=tag;
                queued+=work>>32;
                if(tag&79){++ws;compositor+=run;}
                else{++app;clients+=run;}
            }
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            if(before!=load(serial))continue;
            if(!complete || busy>to-from || prior>validation-from ||
               (queued|compositor|clients)>0xffffffffull)return false;
            out[0]=micros(validation-from-prior);
            out[1]=micros(to-from-busy);
            out[2]=ws;out[3]=app;
            out[4]=unsigned(queued);out[5]=unsigned(compositor);out[6]=unsigned(clients);
            out[7]=flags;
            return true;
        }
        return false;
    }
};
