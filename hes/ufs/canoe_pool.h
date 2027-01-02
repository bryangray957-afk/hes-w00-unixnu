#pragma once
#include <stdint.h>
#include "../system/HesUnixnuBase.h"
#ifdef HES_UFS_DATA
#include "canoe_data.h"
#elif defined(HES_ROOT_STAGE)
#include "canoe_root.h"
#endif
#if defined(HES_UFS_DATA) && defined(HES_ROOT_STAGE)
#error "Fixed root buffers are exclusive to volatile Data"
#endif
namespace hesufs {
// The first 64 KiB always has the legacy layout, including the exit record.
// Each extent splits into halves or quarters on demand. Extra command tags
// never address staging memory. Mutate under the pool lock.
struct CanoePool {
    static constexpr unsigned staged=16, slots=64, width=28, bytes=512*1024;
    unsigned clientSlots=staged;
    // All three data windows start 256 pages into an absolute 2 MiB
    // interval. Their digest tables are indexed from the window start.
    static constexpr bool sameGroup(unsigned lba,unsigned pages){
        unsigned origin=lba>=heslba::os0 && lba<heslba::app1 ? unsigned(heslba::os0) : 0;
        return pages && pages<=512-(lba-origin)%512;
    }
    static constexpr unsigned offset(unsigned id){
        unsigned part=id<4?0:id<8?2:id<12?1:3;
        return 65536+((id%4)*width+part*(width/4))*4096;
    }
    static constexpr bool fits(unsigned id,unsigned pages){
        return id<staged && pages && pages<=(id<4?width:id<8?width/2:width/4);
    }
    bool available(unsigned id,unsigned pages) const {
        if(!fits(id,pages) || job[id].state!=Free)return false;
        unsigned lo=offset(id),hi=lo+pages*4096;
        for(unsigned j=id%4;j<staged;j+=4){
            if(job[j].state==Free || job[j].client)continue;
            if(offset(j)<hi && lo<offset(j)+job[j].pages*4096)return false;
        }
        return true;
    }
    static bool validClient(uint64_t pa,unsigned pages,unsigned base){
        uint64_t size=uint64_t(pages)*4096;
        return pages && pages<=width && pa>=0x80000000ull && !(pa&4095) &&
               pa<=(1ull<<36)-size && (pa+size<=base || pa>=uint64_t(base)+bytes);
    }
    struct Scatter {
        uint64_t pa[width]{};
        unsigned count=0;
        bool append(uint64_t p,unsigned base){
            if(count==width || !validClient(p,1,base))return false;
            for(unsigned i=0;i<count;i++)if(pa[i]==p)return false;
            pa[count++]=p;return true;
        }
        bool contiguous() const {
            for(unsigned i=1;i<count;i++)if(pa[i]!=pa[0]+4096*i)return false;
            return count!=0;
        }
    };
    Scatter scatter[staged]{};
    enum State:unsigned {Free,Queued,Active,Ready,Poison};
    struct Job {
        unsigned lba,pages; State state;
        // A staged neighbour has its own tag. A direct pair has one caller
        // and one hardware tag, with two independent S1 ranges in the UCD.
        unsigned second=slots,extra=0;
        // Use the old alignment hole to preserve the independently admitted
        // length. A short final PRD must never turn into a full-width DMA.
        unsigned directPages=0;
        uint64_t client=0;
        const Scatter *sg=nullptr;
        uint64_t client2=0;
#ifdef HES_UFS_DATA
        const hesstore::DataCommand *data=nullptr;
#elif defined(HES_ROOT_STAGE)
        unsigned rootMask=0;
#endif
    };
    Job job[slots]{};
    unsigned fifo[slots]{},head=0,n=0;
    bool failed=false;
#ifdef HES_ROOT_STAGE
    unsigned rootUsed=0;
    // A separate tag and a disjoint set of buffers for every borrower.
    // The dispatch gate covers admission through enqueue and final release.
    unsigned submitRoot(unsigned lba,unsigned pages,uint64_t client=0){
        if(failed || n>=slots || clientSlots>slots || !RootRead::allowed(lba,pages))return slots;
        if(client && !RootRead::inClient(client,pages))return slots;
        const unsigned mask=client?RootRead::direct:RootRead::choose(rootUsed,pages);
        if(!mask)return slots;
        unsigned limit=RootRead::chunks(pages)>2 && clientSlots>staged?staged:clientSlots;
        for(unsigned k=limit;k;){
            unsigned id=--k;
            if(job[id].state!=Free)continue;
            job[id]={lba,pages,Queued};
            job[id].client=client?client:RootRead::address(__builtin_ctz(mask));
            if(client)job[id].directPages=pages;
            job[id].rootMask=mask;
            if(!client)rootUsed|=mask;
            fifo[(head+n++)%slots]=id;
            return id;
        }
        return slots;
    }
#endif
#ifdef HES_UFS_DATA
    using Data=hesstore::DataCommand;
    Data dataCommands[slots]{};
    unsigned dataStatus[slots]{};
    // Keep commands in their tag, not on a caller stack. A completed
    // command can be retried only on BUSY or TASK SET FULL.
    unsigned submitData(const Data &cmd,unsigned phase){
        if(failed || n>=slots || !cmd.valid(phase) || clientSlots>slots)return slots;
        unsigned limit=cmd.nr>2 && clientSlots>staged?staged:clientSlots;
        for(unsigned k=limit;k;){
            unsigned i=--k;
            if(job[i].state!=Free)continue;
            dataCommands[i]=cmd;dataStatus[i]=0;
            job[i]={cmd.lba,cmd.length,Queued};
            job[i].data=&dataCommands[i];
            // Even a command with no payload needs a tag, never space
            // in the retained bounce pool and never an adjacent merge.
            job[i].client=Data::bus;
            fifo[(head+n++)%slots]=i;
            return i;
        }
        return slots;
    }
#endif
    unsigned submit(unsigned lba,unsigned pages,uint64_t client=0,const Scatter *sg=nullptr,uint64_t client2=0){
        if(failed || !pages || pages>(client2?2:1)*width || n>=slots)return slots;
        // Direct DMA only needs a command tag. Allocate from the top so
        // the low tags can still serve full-size staging extents.
        if(sg && (!client || sg->count!=pages || sg->pa[0]!=client))return slots;
        if(client2 && (!client || sg || pages<=width || !sameGroup(lba,pages)))return slots;
        unsigned limit=client && !sg ? clientSlots:staged;
        if(limit>slots)return slots;
        for(unsigned k=0;k<limit;k++){
            unsigned i=client?limit-1-k:k;
            if(client?job[i].state!=Free:!available(i,pages))continue;
            job[i]={lba,client2?width:pages,Queued};
            job[i].client=client;
            if(client2){job[i].client2=client2;job[i].extra=pages-width;job[i].directPages=pages;}
            if(sg){scatter[i]=*sg;job[i].sg=&scatter[i];}
            fifo[(head+n++)%slots]=i;return i;
        }
        return slots;
    }
#ifdef HES_STAGE_MEDIUM
    // Under the dispatch gate. Pack one extent at a time from its tail.
    // Preserve two complete extents for streaming and table reads.
    unsigned stageMedium(unsigned lba,unsigned pages){
        if(failed || n>=slots || pages<5 || !sameGroup(lba,pages))return slots;
#ifdef HES_STAGE_TOUCH
        if(pages>width || (pages>width/2 && n))return slots;
#else
        if(pages>width/2)return slots;
#endif
        unsigned full=0;
        for(unsigned i=0;i<4;i++)full+=available(i,width);
        // Never queue behind existing work or take the last two complete
        // extents. A large loan starts at the head of a wholly free extent.
        const bool large=pages>width/2;
        if(full<(large?3u:2u))return slots;
        for(unsigned i=0;i<4;i++){
            if(large && !available(i,width))continue;
            if(full==2 && available(i,width))continue;
            for(unsigned part=large?1:4;part;--part){
                unsigned id=i+4*(part-1);
                if(!available(id,pages))continue;
                job[id]={lba,pages,Queued};
                fifo[(head+n++)%slots]=id;
                return id;
            }
        }
        return slots;
    }
#endif
    unsigned take(){
        if(!n || failed)return slots;
        unsigned i=fifo[head];head=(head+1)%slots;--n;
        job[i].state=Active;return i;
    }
    void finish(unsigned a,unsigned b,bool ok){
        if(!ok){
            failed=true;n=0;
            for(auto &j:job)if(j.state!=Ready)j.state=Poison;
            return;
        }
        job[a].state=Ready;
        if(b<staged)job[b].state=Ready;
    }
    void release(unsigned id){
        if(id>=slots || job[id].state!=Ready)return;
#ifdef HES_ROOT_STAGE
        if(!failed)rootUsed&=~job[id].rootMask;
#endif
        job[id].state=failed?Poison:Free;
    }
};
static_assert(CanoePool::offset(3)+CanoePool::width*4096==CanoePool::bytes,"DMA pool bounds");
}
