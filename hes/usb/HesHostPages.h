// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include <stddef.h>
namespace hesusb {
// Only a live xHCI IOMapper owns this interface. The role worker must
// disconnect it (under the mapper lock) before releasing the CB3 lease.
struct HostRequest {
    uintptr_t memory,command;
    uint64_t offset,length,alignment;
    unsigned bits,access;
    void *source;
    bool (*segment)(void *,uint64_t,uint64_t &,uint64_t &);
};
struct HostBinding {
    void *cookie;
    bool (*map)(void *,const HostRequest &,uint64_t &,uint64_t &);
    bool (*unmap)(void *,uintptr_t,uintptr_t,uint64_t,uint64_t);
    uint64_t (*physical)(void *,uint64_t);
};
// IO addresses never overlap board RAM. A command gets only its wired
// pages, plus an unmapped guard. Map/unmap and teardown are serialized by
// the IOMapper, not by the UFS lock. Tables are prebuilt empty at attach.
// Neither fragmented RAM nor 16 KiB VM pages force an identity mapping.
template<class Memory> struct HostPages {
    static constexpr uint64_t page=4096,block=1ULL<<21,ceiling=1ULL<<36;
    static constexpr uint64_t base=0x40000000,capacity=1ULL<<30;
    static constexpr uint64_t addrMask=ceiling-page,leaf=0x0060000000000f47ULL;
    static constexpr unsigned maxTables=3+capacity/block,slabs=16,per=256;
    static constexpr unsigned groups=(maxTables+3)/4,buckets=1024;
    struct Frame {uint64_t pa;unsigned next;};
    struct Entry {
        uintptr_t memory,command;
        uint64_t address,length;
        unsigned pages,previous,next,hash;
    };
    static_assert(sizeof(Entry)*per<=4*page,"USB lease metadata");
    uint8_t *storage[groups+slabs]{};
    Frame frames[(groups+slabs)*4]{};
    unsigned frameHeads[buckets]{},leaseHeads[buckets]{};
    unsigned used=0,allocated=0,freeHead=0,head=0,tail=0,nleases=0;
    unsigned mapped=0,peak=0;
    uint64_t low=0,high=0,limit=0;
    unsigned shift=0;
    bool published=false;
    // The IOMapper and the USB role worker run on separate threads.
    // Only this fault latch is sampled by the worker before disconnect.
    unsigned failed=0;
    unsigned fault()const{return __atomic_load_n(&failed,__ATOMIC_ACQUIRE);}
    void poison(unsigned code){__atomic_store_n(&failed,code,__ATOMIC_RELEASE);}
    HostPages()=default;
    HostPages(const HostPages &)=delete;
    HostPages &operator=(const HostPages &)=delete;
    static unsigned bucket(uint64_t pa){return unsigned((pa>>12)^(pa>>22))&(buckets-1);}
    bool reserved(uint64_t pa)const{
        for(unsigned n=frameHeads[bucket(pa)];n;n=frames[n-1].next)
            if(frames[n-1].pa==pa)return true;
        return false;
    }
    uint64_t root()const{return used?frames[0].pa:0;}
    uint64_t *table(unsigned index)const{
        return reinterpret_cast<uint64_t *>(storage[index/4]+page*(index%4));
    }
    Entry &entry(unsigned index)const{
        return reinterpret_cast<Entry *>(storage[groups+index/per])[index%per];
    }
    // Each 16 KiB allocation is checked as four independent physical
    // pages, including padding and the private DMA lease bookkeeping.
    bool allocate(unsigned group){
        auto *p=Memory::alloc(4*page);
        if(!p)return false;
        storage[group]=p;
        if(uintptr_t(p)&(page-1))return false;
        __builtin_memset(p,0,4*page);
        for(unsigned i=0;i<4;i++){
            auto *v=p+i*page;
            const uint64_t pa=Memory::translate(v);
            if((pa&(page-1)) || pa<0x80000000ULL || pa>=ceiling || reserved(pa) ||
               Memory::translate(v+page-1)!=pa+page-1)return false;
            const unsigned slot=4*group+i,hash=bucket(pa);
            frames[slot]={pa,frameHeads[hash]};frameHeads[hash]=slot+1;
        }
        return true;
    }
    bool prepare(uint64_t first,uint64_t end,unsigned vmShift){
        if(used || storage[0] || published || (vmShift!=12 && vmShift!=14) ||
           first<0x80000000ULL || first>=end || end>ceiling ||
           ((first|end)&((1ULL<<vmShift)-1)))return false;
        low=first;high=end;shift=vmShift;
        const uint64_t span=end-first>=capacity?capacity:(end-first+block-1)&~(block-1);
        limit=base+span;
        allocated=unsigned((3+span/block+3)/4);
        for(unsigned i=0;i<allocated;i++)if(!allocate(i))return false;
        for(unsigned i=0;i<slabs;i++)if(!allocate(groups+i))return false;
        used=unsigned(3+span/block);
        // Exactly one populated L1 entry and no 2 MiB block mappings.
        table(0)[0]=frames[1].pa|3;
        table(1)[base>>30]=frames[2].pa|3;
        for(unsigned i=3;i<used;i++)table(2)[i-3]=frames[i].pa|3;
        for(unsigned i=1;i<per*slabs;i++)entry(i).next=i+1<per*slabs?i+1:0;
        freeHead=1;
        for(unsigned i=0;i<used;i++)Memory::clean(table(i),page);
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        published=true;
        return true;
    }
    uint64_t &pte(uint64_t bus)const{
        return table(3+unsigned((bus-base)>>21))[(bus>>12)&511];
    }
    uint64_t descriptor(uint64_t bus)const{
        return published && !fault() && bus>=base && bus<limit?pte(bus):0;
    }
    uint64_t physical(uint64_t bus)const{
        const uint64_t d=descriptor(bus);
        return (d&3)==3?(d&addrMask)|(bus&(page-1)):0;
    }
    static uint64_t after(const Entry &e){
        return (e.address&~(page-1))+(uint64_t(e.pages)+1)*page;
    }
    // Common case is O(1) append and hashed removal. Reuse a retired
    // interval only when all of its invalidations have completed.
    bool hole(uint64_t alignment,uint64_t size,uint64_t &bus,unsigned &prev)const{
        const auto align=[&](uint64_t p){return (p+alignment-1)&~(alignment-1);};
        prev=tail;bus=align(tail?after(entry(tail)):base);
        if(bus+size<=limit)return true;
        prev=0;bus=base;
        for(unsigned i=head;i;i=entry(i).next){
            if(bus+size<=(entry(i).address&~(page-1)))return true;
            prev=i;bus=align(after(entry(i)));
        }
        return false;
    }
    void publish(uint64_t bus,unsigned pages,bool clear){
        while(pages){
            unsigned n=512-unsigned((bus>>12)&511);
            if(n>pages)n=pages;
            auto *slot=&pte(bus);
            if(clear)__builtin_memset(slot,0,n*sizeof(uint64_t));
            const auto line=uintptr_t(slot)&~uintptr_t(63);
            Memory::clean(reinterpret_cast<uint64_t *>(line),uintptr_t(slot+n)-line);
            bus+=page*n;pages-=n;
        }
    }
    static bool contiguousSegment(uint64_t pa,uint64_t &bytes,uint64_t remaining){
        if(!pa || !bytes || pa>=ceiling)return false;
        if(bytes>remaining)bytes=remaining;
        return bytes<=ceiling-pa;
    }
    template<class Managed,class Sync> bool map(const HostRequest &r,uint64_t &out,uint64_t &length,
                                               Managed managed,Sync &sync){
        out=length=0;
        if(!published || fault() || !freeHead || !r.memory || !r.command || !r.segment ||
           !r.length || r.length>limit-base-page || r.offset>UINT64_MAX-r.length ||
           !r.access || r.access>3 || r.bits<31 || r.bits>64 ||
           r.alignment>capacity || (r.alignment && (r.alignment&(r.alignment-1))))return false;
        const uint64_t alignment=r.alignment<page?page:r.alignment;
        uint64_t bytes=0,front=0;
        bool split=false;
        // Count only the descriptor's actual runs. A partial boundary in
        // a scatter/gather descriptor needs the XNU multisegment layout.
        for(uint64_t pos=0;pos<r.length;){
            uint64_t pa=0,n=0;
            if(!r.segment(r.source,r.offset+pos,pa,n) || !contiguousSegment(pa,n,r.length-pos))return false;
            const uint64_t offset=pa&(page-1);
            if(!pos)front=offset;
            if((pos && offset) || (pos+n<r.length && ((pa+n)&(page-1))))split=true;
            bytes+=(offset+n+page-1)&~(page-1);
            if(bytes>limit-base-page)return false;
            pos+=n;
        }
        if(r.alignment && (front&(r.alignment-1)))return false;
        unsigned prev=0;
        uint64_t bus=0;
        if(!hole(alignment,bytes+page,bus,prev) || !sync.valid())return false;
        const uint64_t attr=leaf|(r.access==1?0x80u:0u);
        unsigned filled=0;
        auto rollback=[&](){
            if(filled){
                publish(bus,filled,true);
                if(!sync.revoke(bus,filled*page))poison(1);
            }
            return false;
        };
        uint64_t at=0;
        bool secondSplit=false;
        for(uint64_t pos=0;pos<r.length;){
            uint64_t pa=0,n=0;
            if(!r.segment(r.source,r.offset+pos,pa,n) || !contiguousSegment(pa,n,r.length-pos) ||
               (!pos && (pa&(page-1))!=front))return rollback();
            const uint64_t end=pa+n;
            if((pos && (pa&(page-1))) || (pos+n<r.length && (end&(page-1))))secondSplit=true;
            for(uint64_t p=pa&~(page-1);p<end;p+=page){
                if(at>=bytes || p<low || p>=high || reserved(p) || !managed(unsigned(p>>shift)))
                    return rollback();
                auto &d=pte(bus+at);
                if(d){poison(2);return rollback();}
                d=p|attr;
                ++filled;at+=page;
            }
            pos+=n;
        }
        if(at!=bytes || split!=secondSplit || !sync.valid())return rollback();
        publish(bus,filled,false);
        // All non-leaf tables were published before binding the stream.
        // No positive translation may survive removal of a prior lease.
        if(!sync.valid())return rollback();
        unsigned index=freeHead;
        auto &e=entry(index);
        freeHead=e.next;
        const unsigned next=prev?entry(prev).next:head;
        auto &hash=leaseHeads[bucket(bus)];
        e={r.memory,r.command,bus+front,split?bytes:r.length,filled,prev,next,hash};
        if(prev)entry(prev).next=index;else head=index;
        if(next)entry(next).previous=index;else tail=index;
        hash=index;
        out=e.address;length=e.length;
        mapped+=filled;++nleases;
        if(peak<mapped)peak=mapped;
        return true;
    }
    template<class Sync> bool unmap(uintptr_t memory,uintptr_t command,uint64_t address,uint64_t length,Sync &sync){
        if(!published || fault() || !address || !length || !memory || !command)return false;
        auto *link=&leaseHeads[bucket(address)];
        while(*link && entry(*link).address!=address)link=&entry(*link).hash;
        if(!*link)return false;
        auto &e=entry(*link);
        if(e.memory!=memory || e.command!=command || e.length!=length)return false;
        if(!sync.valid()){poison(3);return false;}
        const uint64_t bus=address&~(page-1);
        publish(bus,e.pages,true);
        if(!sync.revoke(bus,page*e.pages)){poison(4);return false;}
        if(e.previous)entry(e.previous).next=e.next;else head=e.next;
        if(e.next)entry(e.next).previous=e.previous;else tail=e.previous;
        mapped-=e.pages;--nleases;
        const unsigned index=*link;
        *link=e.hash;e={};e.next=freeHead;freeHead=index;
        return true;
    }
    // Only called before publication or after halt, stream removal and
    // final ASID invalidation. Quarantine retains the tables on failure.
    void release(){
        for(auto &p:storage)if(p){Memory::release(p,4*page);p=nullptr;}
        __builtin_memset(frameHeads,0,sizeof frameHeads);
        __builtin_memset(leaseHeads,0,sizeof leaseHeads);
        used=allocated=freeHead=head=tail=nleases=mapped=peak=failed=0;
        low=high=limit=0;shift=0;published=false;
    }
};
}
