#pragma once
#include "data_admission.h"
struct NativeUfsStoreRun { uint64_t rel; uint32_t blocks; void *dst; };

namespace hesstore {
// Board owns prepared, stable DMA memory, the MCQ dispatch gate and one
// mutex for metadata or misaligned I/O. The rest is shared by host tests.
// Only NativeRamBlock can publish a volume. The authenticated root devices
// and the external seed never use this interface.
template<class Board> class DataService {
    using C=DataCommand;
    using A=DataAdmission;
    unsigned phase=C::Closed,attempted=0,opened=0,blocked=0;
    unsigned state()const{return __atomic_load_n(&phase,__ATOMIC_ACQUIRE);}
    void set(unsigned value){__atomic_store_n(&phase,value,__ATOMIC_RELEASE);}
    bool batch(const C *cmd,unsigned count){
        if(!count || count>C::runs || __atomic_load_n(&blocked,__ATOMIC_ACQUIRE))return false;
        unsigned used=0;
        for(unsigned k=0;k<count;++k){
            if(!cmd[k].valid(state()))return false;
            for(unsigned j=0;j<cmd[k].nr;j++){
                unsigned bit=1u<<cmd[k].run[j].index;
                if(used&bit)return false;
                used|=bit;
            }
        }
        if(board.submit(cmd,count))return true;
        // Never replay a write with an ambiguous outcome. Keep the phase
        // stable until already admitted jobs have drained.
        __atomic_store_n(&blocked,1u,__ATOMIC_RELEASE);
        return false;
    }
    bool small(C::Kind kind,unsigned lba,unsigned n,void *dst,const void *src){
        C c{kind,lba};
        if(!c.append(C::scratch,n) || !c.valid(state()) || (dst!=nullptr)!=c.inbound() ||
           (src!=nullptr)!=c.write())return false;
        board.lock();
        auto temp=buffer(C::scratch);
        if(src)memcpy(temp,src,n*C::page);
        else if(state()!=C::Mounted)memset(temp,0xa5,n*C::page);
        bool ok=batch(&c,1);
        if(ok && dst)memcpy(dst,temp,n*C::page);
        board.unlock();
        return ok;
    }
    unsigned stageOf(const void *p){
        for(unsigned i=0;i<C::stages;i++)if(buffer(i)==p)return i;
        return C::count;
    }
    bool transfer(uint64_t rel,unsigned n,uint8_t *dst,const uint8_t *src,bool fua){
        if(!ready() || !C::inside(rel,n) || bool(dst)==bool(src))return false;
        constexpr uint64_t data=blocks-pages;
        if(src && (!rel || (rel<data && n!=1)))return false;
        auto kind=dst?C::Read:(fua?C::Fua:C::Cached);
        unsigned slot=stageOf(dst?dst:src);
        if(slot<C::stages){
            C cmd{kind,unsigned(first+rel)};
            return cmd.append(slot,n) && batch(&cmd,1);
        }
        // Bitmap and stack headers are not permanently DMA-mapped. Keep
        // their CPU cache lines completely out of the non-coherent stream.
        while(n){
            unsigned step=n>C::prdPages?C::prdPages:n;
            if(!small(kind,unsigned(first+rel),step,dst,src))return false;
            if(dst)dst+=step*C::page;
            else src+=step*C::page;
            rel+=step;n-=step;
        }
        return true;
    }

    friend struct DataAdmission;
    bool start(){
        if(!board.start(&phase))return false;
        set(C::Inspect);
        return true;
    }
    uint8_t *buffer(unsigned i){return board.buffer(i);}
    bool pinned(){return board.pinned();}
    bool gpt(unsigned lba,unsigned n,void *p){return small(C::Gpt,lba,n,p,nullptr);}
    bool header(void *p){return small(C::Read,unsigned(first),1,p,nullptr);}
    bool publish(const void *p){
        if(state()!=C::Inspect)return false;
        set(C::Publish);
        return small(C::Header,unsigned(first),1,nullptr,p);
    }
    void progress(uint64_t n){board.progress(n);}
    bool scan(uint64_t rel,unsigned n){
        if(state()!=C::Inspect || !C::inside(rel,n) || n>C::stages*C::prdPages)return false;
        C cmd[C::runs]{};
        unsigned count=0,stage=0;
        while(n){
            C &c=cmd[count++];
            c.lba=unsigned(first+rel);
            while(n && c.nr<C::runs){
                unsigned step=n>C::prdPages?C::prdPages:n;
                if(!c.append(stage,step))return false;
                // A clean status with a stale/untouched destination cannot
                // turn into evidence that a sector was blank.
                memset(buffer(stage++),0xa5,step*C::page);
                rel+=step;n-=step;
            }
        }
        return batch(cmd,count);
    }
    bool flush(){
        C c{C::Sync};
        return batch(&c,1);
    }
public:
    Board board{};
    unsigned attach(const uint8_t *seed,unsigned probe,bool allowed){
        if(__atomic_exchange_n(&attempted,1u,__ATOMIC_ACQ_REL))return A::Disabled;
        auto result=A::admit(*this,seed,probe,allowed);
        bool accepted=result==A::Resume || result==A::Fresh;
        set(accepted?C::Mounted:C::Failed);
        return result;
    }
    bool mounted()const{
        return state()==C::Mounted && !__atomic_load_n(&blocked,__ATOMIC_ACQUIRE);
    }
    bool ready()const{return mounted() && __atomic_load_n(&opened,__ATOMIC_ACQUIRE);}
    bool open(uint64_t n,uint64_t *base,const char **why){
        bool ok=mounted() && n==blocks && board.pinned() &&
                !__atomic_exchange_n(&opened,1u,__ATOMIC_ACQ_REL);
        if(ok && base)*base=first;
        if(why)*why=ok?"ok":"HES Data not admitted";
        return ok;
    }
    uint8_t *stage(unsigned i){return ready() && i<C::stages?buffer(i):nullptr;}
    bool read(uint64_t b,unsigned n,void *p){
        return transfer(b,n,static_cast<uint8_t *>(p),nullptr,false);
    }
    bool write(uint64_t b,unsigned n,const void *p,bool fua){
        return transfer(b,n,nullptr,static_cast<const uint8_t *>(p),fua);
    }
    bool sync(){return ready() && flush();}
    bool readv(const NativeUfsStoreRun *runs,unsigned n){
        if(!ready() || !runs || !n || n>C::runs)return false;
        C cmd[C::runs]{};
        unsigned commands=0;
        bool mapped=true;
        for(unsigned k=0;k<n;++k){
            auto &r=runs[k];
            if(!r.dst || !C::inside(r.rel,r.blocks) || r.blocks>C::prdPages)return false;
            for(unsigned j=0;j<k;++j)if(runs[j].dst==r.dst)return false;
            auto index=stageOf(r.dst);
            if(index>=C::stages){mapped=false;continue;}
            unsigned lba=unsigned(first+r.rel);
            if(!commands || cmd[commands-1].lba+cmd[commands-1].length!=lba)
                cmd[commands++].lba=lba;
            if(!cmd[commands-1].append(index,r.blocks))return false;
        }
        // Consecutive logical runs can share one 1 MiB command even when
        // their destination stages are scattered. Gaps run concurrently.
        if(mapped)return batch(cmd,commands);
        for(unsigned k=0;k<n;++k)
            if(!read(runs[k].rel,runs[k].blocks,runs[k].dst))return false;
        return true;
    }
};
}
