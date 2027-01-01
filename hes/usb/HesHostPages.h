// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include <stddef.h>
namespace hesusb {
// 26C5035r AppleUSBXHCI consumes physical addresses. The USB stream has
// its own stage-1 translation, not a bypass. Identity map only managed
// memory above the kernel image and below vm_last_phys, split holes on
// 4 KiB boundaries, and then remove the translation tables themselves.
// USB devices can request transfers only through the xHCI host controller.
// Table storage is wired until HCHalted, stream removal and ASID invalidation.
template<class Memory> struct HostPages {
    static constexpr uint64_t page=4096,block=1ULL<<21,ceiling=1ULL<<36;
    static constexpr uint64_t addrMask=ceiling-page,leaf=0x0060000000000f47ULL;
    // The architectural bound is one L3 per 2 MiB, one L2 per
    // GiB and two upper levels. Only allocate populated chunks. A sparse
    // 16 GiB machine can require thousands of L3s even with 16 KiB VM.
    static constexpr unsigned limit=unsigned(ceiling/block+ceiling/(1ull<<30)+2);
    static constexpr unsigned slots=512,buckets=1024;
    struct Table {uint64_t *va;uint64_t pa;unsigned next;};
    struct Chunk {Table tables[slots];uint8_t *batches[slots/4];};
    static_assert(sizeof(Chunk)<=4*page,"table metadata overflow");
    Chunk firstChunk{};
    Chunk *extra[(limit-1)/slots]{};
    unsigned heads[buckets]{};
    unsigned used=0;
    Chunk *chunk(unsigned i)const{
        return i<slots?const_cast<Chunk *>(&firstChunk):extra[i/slots-1];
    }
    const Table &entryAt(unsigned i)const{return chunk(i)->tables[i%slots];}
    static unsigned bucket(uint64_t pa){return unsigned((pa>>12)^(pa>>22))&(buckets-1);}
    uint64_t mapped=0;
    bool published=false;
    HostPages()=default;
    HostPages(const HostPages &)=delete;
    HostPages &operator=(const HostPages &)=delete;
    uint64_t root() const {return used?entryAt(0).pa:0;}
    uint64_t *lookup(uint64_t addr) const {
        for(unsigned n=heads[bucket(addr)];n;){
            const auto &t=entryAt(n-1);
            if(t.pa==addr)return t.va;
            n=t.next;
        }
        return nullptr;
    }
    uint64_t *create(uint64_t &entry){
        if(entry || used>=limit || published)return nullptr;
        auto *c=chunk(used);
        if(!c){
            auto *raw=Memory::alloc(4*page);
            if(!raw)return nullptr;
            __builtin_memset(raw,0,4*page);
            c=reinterpret_cast<Chunk *>(raw);
            extra[used/slots-1]=c;
        }
        const unsigned group=(used%slots)/4;
        if(!(used&3)){
            if(c->batches[group])return nullptr;
            auto *p=Memory::alloc(4*page);
            if(!p)return nullptr;
            c->batches[group]=p;
        }
        uint8_t *ptr=c->batches[group]+(used&3)*page;
        const uint64_t pa=Memory::translate(ptr);
        if((uintptr_t(ptr)&4095) || (pa&4095) || pa<0x80000000ULL || pa>=ceiling ||
           Memory::translate(ptr+page-1)!=pa+page-1 || lookup(pa))return nullptr;
        __builtin_memset(ptr,0,page);
        auto &head=heads[bucket(pa)];
        auto &t=c->tables[used%slots];
        t={reinterpret_cast<uint64_t *>(ptr),pa,head};
        head=++used;
        entry=pa|3;
        return t.va;
    }
    uint64_t *findL2(uint64_t pa) const {
        if(pa>=ceiling || used<2)return nullptr;
        const uint64_t link=entryAt(1).va[pa>>30];
        return (link&3)==3?lookup(link&addrMask):nullptr;
    }
    uint64_t descriptor(uint64_t pa) const {
        auto *l2=findL2(pa);
        if(!l2)return 0;
        const uint64_t entry=l2[(pa>>21)&511];
        if((entry&3)==1)return entry;
        const auto *l3=(entry&3)==3?lookup(entry&addrMask):nullptr;
        return l3?l3[(pa>>12)&511]:0;
    }
    bool exclude(uint64_t pa){
        auto *l2=findL2(pa);
        if(!l2)return true;
        auto &entry=l2[(pa>>21)&511];
        if(!entry)return true;
        if((entry&3)==1){
            const uint64_t base=pa&~(block-1);
            if(entry!=(base|(leaf&~2ULL)))return false;
            entry=0;
            auto *l3=create(entry);
            if(!l3)return false;
            for(unsigned i=0;i<512;i++)l3[i]=(base+i*page)|leaf;
        }
        auto *l3=(entry&3)==3?lookup(entry&addrMask):nullptr;
        if(!l3)return false;
        auto &pte=l3[(pa>>12)&511];
        if(pte && pte!=(pa|leaf))return false;
        if(pte){pte=0;--mapped;}
        return true;
    }
    template<class Managed> bool prepare(uint64_t first,uint64_t end,unsigned shift,Managed managed){
        if(used || firstChunk.batches[0] || published || (shift!=12 && shift!=14) ||
           first<0x80000000ULL || first>=end || end>ceiling ||
           ((first|end)&((1ULL<<shift)-1)))return false;
        uint64_t rootDesc=0;
        auto *l0=create(rootDesc);
        auto *l1=l0?create(l0[0]):nullptr;
        if(!l1)return false;
        unsigned sub=1u<<(shift-12);
        for(uint64_t b=first&~(block-1);b<end;b+=block){
            uint64_t valid[8]={};
            unsigned count=0;
            for(unsigned i=0;i<512;i+=sub){
                const uint64_t p=b+i*page;
                if(p<first || p>=end || !managed(unsigned(p>>shift)))continue;
                valid[i/64]|=((1ULL<<sub)-1)<<(i%64);count+=sub;
            }
            if(!count)continue;
            auto &link=l1[b>>30];
            auto *l2=link?lookup(link&addrMask):create(link);
            if(!l2)return false;
            auto &entry=l2[(b>>21)&511];
            if(count==512)entry=b|(leaf&~2ULL);
            else{
                auto *l3=create(entry);
                if(!l3)return false;
                for(unsigned i=0;i<512;i++)
                    if(valid[i/64]&(1ULL<<(i%64)))l3[i]=(b+i*page)|leaf;
            }
            mapped+=count;
        }
        // A split can allocate a new table in a different block. Walk to
        // the final high-water mark, including partial backing allocations.
        for(unsigned i=0;i<((used+3)&~3u);i++){
            auto *c=chunk(i);
            if(i>=slots && i%slots==0){
                // Metadata is also private. Exclusion can itself cause
                // another split or a new metadata chunk.
                for(unsigned j=0;j<4;j++){
                    auto *ptr=reinterpret_cast<uint8_t *>(c)+j*page;
                    const auto pa=Memory::translate(ptr);
                    if(!pa || (pa&(page-1)) || pa>=ceiling || lookup(pa) ||
                       Memory::translate(ptr+page-1)!=pa+page-1 || !exclude(pa))return false;
                }
            }
            auto *addr=c->batches[(i%slots)/4]+(i&3)*page;
            const auto pa=Memory::translate(addr);
            if(!pa || (pa&(page-1)) || pa>=ceiling ||
               Memory::translate(addr+page-1)!=pa+page-1 || !exclude(pa))return false;
        }
        if(!mapped)return false;
        for(unsigned i=0;i<used;++i){
            const auto &t=entryAt(i);
            if(descriptor(t.pa) || Memory::translate(reinterpret_cast<uint8_t *>(t.va))!=t.pa)
                return false;
            Memory::clean(t.va,page);
        }
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        published=true;
        return true;
    }
    // The caller is the sole SMMU lease owner. Never called on quarantine.
    void release(){
        auto freeChunk=[](Chunk *c){
            for(auto &p:c->batches)if(p){Memory::release(p,4*page);p=nullptr;}
        };
        freeChunk(&firstChunk);
        for(auto &c:extra)if(c){
            freeChunk(c);Memory::release(reinterpret_cast<uint8_t *>(c),4*page);c=nullptr;
        }
        __builtin_memset(heads,0,sizeof heads);
        used=0;mapped=0;published=false;
    }
};
}
