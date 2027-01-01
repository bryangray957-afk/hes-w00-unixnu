// HES Data goes through the same MCQ owners as verified root reads. The
// firmware single-slot transport is permanently read-only in this profile.
extern "C++" {
#include "../system/data_service.h"
struct HesDataBoard {
    using C=hesstore::DataCommand;
    IOLock *metadata=nullptr;
    unsigned *phase=nullptr;
    uint64_t started=0;
    unsigned now()const{return __atomic_load_n(phase,__ATOMIC_ACQUIRE);}
    uint8_t *buffer(unsigned i){return hesDataMemory.va[i];}
    void lock(){IOLockLock(metadata);}
    void unlock(){IOLockUnlock(metadata);}
    bool pinned(){
        if(!diskLock || !hesStoreValidated || !hesDataMemory.ready ||
           !hesWideLimit() || !hesUfsDomain.attached())return false;
        hesDiskEnter();
        auto &e=canoeIO.engine;
        bool ok=!__atomic_load_n(&storageFail,__ATOMIC_ACQUIRE) &&
                e.rings>2 && e.extraMem && e.active && !e.failed &&
                hesUfsDomain.held(true) && canoeIO.held();
        IOLockUnlock(diskLock);
        return ok;
    }
    bool start(unsigned *p){
        if(phase || !p || !pinned() || !(metadata=IOLockAlloc()))return false;
        hesDiskEnter();
        phase=p;
        canoeIO.engine.dataPhase=p;
        IOLockUnlock(diskLock);
        started=hesBootMs();
        return true;
    }
    void progress(uint64_t done){
        if((done&0xfffff) && done!=hesstore::blocks)return;
        char line[80];
        snprintf(line,sizeof line,"MARK DATA CHECK pages=%u ms=%u",unsigned(done),
                 unsigned(hesBootMs()-started));
        hes_record(line);
    }
    void cache(const C &c,bool after){
        // Only these dedicated 4K-aligned, prepared stages ever reach a
        // PRD. Never invalidate the CPU's source after a WRITE(10).
        if(!c.nr || (after && !c.inbound()))return;
        for(unsigned k=0;k<c.nr;++k){
            uintptr_t p=uintptr_t(buffer(c.run[k].index));
            const auto end=p+c.run[k].pages*C::page;
            if(after){
                for(;p<end;p+=diskIO.stride)__asm__ volatile("dc ivac, %0"::"r"(p):"memory");
            }else if(c.inbound()){
                for(;p<end;p+=diskIO.stride)__asm__ volatile("dc civac, %0"::"r"(p):"memory");
            }else{
                for(;p<end;p+=diskIO.stride)__asm__ volatile("dc cvac, %0"::"r"(p):"memory");
            }
        }
    }
    uint64_t ticks[3]{};
    unsigned ops[3]{},volume[2]{},high=0,alerts=0;
    void account(const C *cmd,unsigned count,unsigned sent,uint64_t t0,bool ok){
        const unsigned k=cmd->inbound()?0:cmd->write()?1:2;
        const uint64_t dt=hesDeviceClock()-t0;
        __atomic_add_fetch(ticks+k,dt,__ATOMIC_RELAXED);
        unsigned total=0;
        for(unsigned i=0;i<sent;i++)total+=cmd[i].length;
        if(k<2)__atomic_add_fetch(volume+k,total,__ATOMIC_RELAXED);
        const unsigned n=__atomic_add_fetch(ops+k,sent,__ATOMIC_RELAXED);
        unsigned peak=__atomic_load_n(&high,__ATOMIC_RELAXED);
        const unsigned us=unsigned(dt*10/192);
        while(peak<us && !__atomic_compare_exchange_n(&high,&peak,us,false,
                __ATOMIC_RELAXED,__ATOMIC_RELAXED)){}
        if(!ok){
            if(__atomic_add_fetch(&alerts,1u,__ATOMIC_RELAXED)>3)return;
        }else if(n>count && (n&2047)>=sent && !(k==2 && !(n&31)))return;
        char line[124];
        snprintf(line,sizeof line,"MARK DATA IO ok=%u k=%u n=%u pages=%u us=%llu max=%u",
            unsigned(ok),k,n,k==2?0u:__atomic_load_n(volume+k,__ATOMIC_RELAXED),
            (unsigned long long)(__atomic_load_n(ticks+k,__ATOMIC_RELAXED)*10/192),
            __atomic_load_n(&high,__ATOMIC_RELAXED));
        hes_record(line);
    }
    bool submit(const C *cmd,unsigned count){
        if(!phase || !count || count>C::runs || !hesWideLimit())return false;
        auto &s=dispatchIO;
        const unsigned state=now();
        uint64_t start=hesDeviceClock();
        for(unsigned i=0;i<count;++i){
            if(!cmd[i].valid(state))return false;
            cache(cmd[i],false);
        }
        __asm__ volatile("dsb sy":::"memory");
        bool ok=true;
        unsigned next=0;
        while(next<count && ok){
            unsigned ids[C::runs]{},n=0;
            IOLockLock(s.gate);
            while(next+n<count){
                if(s.pool.failed || __atomic_load_n(&storageFail,__ATOMIC_ACQUIRE)){
                    ok=false;break;
                }
                unsigned id=s.pool.submitData(cmd[next+n],state);
                if(id!=s.pool.slots){ids[n++]=id;continue;}
                if(n)break; // dispatch our own tags before waiting for more
                ++s.dataWaiters;
                IOLockSleep(s.gate,&s.pool,THREAD_UNINT);
                --s.dataWaiters;
            }
            bool drive=false;
            if(n){
                if(!s.running){
                    s.running=true;
                    // During attach there is no published root. Reap on
                    // the boot thread, avoiding a serial thread-call wait.
                    if(state!=C::Mounted)drive=true;
                    else thread_call_enter(s.worker);
                }else if(s.acceptPeer)s.launchPeer();
                else if(s.waiting)IOLockWakeup(s.gate,&s.joined,true);
            }
            IOLockUnlock(s.gate);
            if(drive)s.drain();
            // Even when a peer has failed, never return with live DMA.
            for(unsigned i=0;i<n;++i){
                unsigned id=ids[i];
                if(!hesWaitSlot(id,true)){ok=false;continue;}
                if(s.pool.dataStatus[id])ok=false;
                cache(cmd[next+i],true);
                hesWideRelease(id);
            }
            next+=n;
        }
        __asm__ volatile("dsb sy":::"memory");
        if(state==C::Mounted || !ok)account(cmd,count,next,start,ok);
        return ok && next==count;
    }
};
static hesstore::DataService<HesDataBoard> hesData;
}
extern "C" unsigned hesDataPrepare(const uint8_t *seed,unsigned probe){
    unsigned v=0,reset=0;
    const bool allowed=hesStoreValidated && PE_parse_boot_argn("hes-data",&v,sizeof v) &&
        v==2 && !PE_parse_boot_argn("data-reset",&reset,sizeof reset);
    unsigned result=hesData.attach(seed,probe,allowed);
    char line[96];
    snprintf(line,sizeof line,"MARK DATA MODE result=%u rw=%u pages=%u ms=%u",
        result,unsigned(hesData.mounted()),unsigned(hesstore::pages),hesBootMs());
    hes_record(line);
    return hesData.mounted()?2:0;
}
extern "C" uint8_t *hesDataStage(unsigned index){return hesData.stage(index);}
extern "C" unsigned native_ufs_store_gpt_check(){
    return hesData.mounted() && hesData.board.pinned()?1u:0xffu;
}
extern "C" int native_ufs_store_open(uint64_t n,uint64_t *base,const char **why){
    return hesData.open(n,base,why);
}
extern "C" int native_ufs_store_read(uint64_t b,uint32_t n,void *dst){
    return hesData.read(b,n,dst);
}
extern "C" int native_ufs_store_readv(const NativeUfsStoreRun *runs,uint32_t n){
    return hesData.readv(runs,n);
}
extern "C" int native_ufs_store_write(uint64_t b,uint32_t n,const void *src){
    return hesData.write(b,n,src,true);
}
extern "C" int native_ufs_store_write_cached(uint64_t b,uint32_t n,const void *src){
    return hesData.write(b,n,src,false);
}
extern "C" int native_ufs_store_sync(){return hesData.sync();}
