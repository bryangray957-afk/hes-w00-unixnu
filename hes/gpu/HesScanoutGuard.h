#pragma once
#include <stdint.h>
#include <stddef.h>

// g.lock serializes the resolved VM write set, issue, claim and release.
// Only busy() crosses the sleep boundary. A key is a generation, never a PA.
// During a rotation the previous, front and queued images are all protected.
// Keep a separate producer record until a new binding is admitted.
struct HesScanoutGuard {
    static constexpr unsigned Leases=3;
    static constexpr unsigned Pages=1440u*2304u*8u/4096u, Buckets=16384;
    static constexpr unsigned BgraPages=1440u*2304u*4u/4096u;
    static constexpr bool framePages(uint64_t n){return n==Pages || n==BgraPages;}
    static constexpr bool fullWrite(uint64_t bytes,uint64_t offset,uint64_t count){
        return !offset && framePages(count) && bytes==count*4096ull;
    }
    static constexpr uint64_t Tag=1ULL<<63;
    enum Result : unsigned {
        Accepted, NoWriter, NotPublished, NotExact, InFlight, Changed, Alias, Locked, Count
    };
    struct Buffer {
        uint32_t page[Pages],index[Buckets];
        // 512 KiB groups, folded every 16 GiB. A clear bit excludes the
        // entire group. A hit, including a folded alias, still needs the
        // original exact PFN comparison under the submission lock.
        static constexpr unsigned Shift=7, Groups=32768, Step=1u<<Shift;
        uint64_t occupied[Groups/64];
        static constexpr unsigned group(uint32_t p){return (p>>Shift)&(Groups-1);}
        uint32_t fence,ring,epoch,pages;
        uint64_t key;
        bool requested;
        // Stored in existing padding. A relation is valid only if BOTH
        // immutable page lists still remember the comparison.
        uint8_t bit,disjoint,disjointTail;

        bool separate(const Buffer &other) const {
            return (disjoint & other.bit) && (other.disjoint & bit);
        }
        void remember(Buffer &other){
            disjoint|=other.bit;
            other.disjoint|=bit;
        }

        static unsigned bucket(uint32_t p){
            return ((p*2654435761u) >> 18);
        }
        bool insert(uint32_t p){
            unsigned b=bucket(p);
            for(unsigned k=0;k<64;++k,b=(b+1)&(Buckets-1)){
                if(!index[b]){index[b]=p;return true;}
                if(index[b]==p)return false;
            }
            return false; // ambiguous layout or unexpectedly long probe
        }
        bool contains(uint32_t p) const {
            unsigned b=bucket(p);
            for(unsigned k=0;k<64;++k,b=(b+1)&(Buckets-1)){
                if(!index[b])return false;
                if(index[b]==p)return true;
            }
            return false; // insert() never places a key beyond this bound
        }
        template<class Span,class Visit>
        static bool ranges(const Span *spans,size_t count,uint64_t bytes,Visit visit){
            if(!spans || !count || !bytes || bytes%4096 || count>bytes/4096)return false;
            for(size_t i=0;i<count;i++){
                const uint64_t pa=spans[i].physical,n=spans[i].bytes;
                if(!pa || !n || ((pa|n)&4095) || n>bytes || pa>=(1ull<<40) ||
                   n>(1ull<<40)-pa)return false;
                if(!visit(uint32_t(pa>>12),uint32_t((pa+n)>>12)))return false;
                bytes-=n;
            }
            return !bytes;
        }
        template<class Span,class Visit>
        static bool walk(const Span *spans,size_t count,uint64_t bytes,Visit visit){
            return ranges(spans,count,bytes,[&](uint32_t p,uint32_t end){
                for(;p<end;++p)if(!visit(p))return false;
                return true;
            });
        }
        template<class Memory> bool samePages(const Memory &m) const {
            if(!pages || uint64_t(pages)*4096!=m.bytes())return false;
            unsigned cursor=0;
            return walk(m.spans(),m.spanCount(),m.bytes(),[&](uint32_t p){
                return page[cursor++]==p;
            }) && cursor==pages;
        }
        template<class Memory> bool capture(const Memory &m){
            disjoint=0;
            pages=0;
            if(!fullWrite(m.bytes(),0,m.bytes()/4096))return false;
            __builtin_memset(index,0,sizeof index);
            __builtin_memset(occupied,0,sizeof occupied);
            unsigned cursor=0;
            if(!walk(m.spans(),m.spanCount(),m.bytes(),[&](uint32_t p){
                const auto g=group(p);
                occupied[g>>6]|=1ull<<(g&63);
                page[cursor++]=p;
                return insert(p);
            }))return false;
            pages=cursor;
            return true;
        }
        template<class Memory> bool overlaps(const Memory &m) const {
            // A malformed scatter list must not grant a writer permission.
            if(!pages)return true;
            return !ranges(m.spans(),m.spanCount(),m.bytes(),[&](uint32_t p,uint32_t end){
                while(p<end){
                    const unsigned g=group(p),next=(p|unsigned(Step-1))+1;
                    const unsigned stop=next<end?next:end;
                    if(!(occupied[g>>6]&(1ull<<(g&63)))){p=stop;continue;}
                    for(;p<stop;++p)if(contains(p))return false;
                }
                return true;
            });
        }
        bool matches(const uint64_t *ptes,unsigned n) const {
            if(!ptes || !framePages(n) || n!=pages)return false;
            for(unsigned i=0;i<n;++i)
                if((ptes[i]&3)!=3 || ((ptes[i]>>12)&0xfffffffffull)!=page[i])return false;
            return true;
        }
    };
    Buffer pool[Leases+1];
    Buffer *live[Leases],*draft,*proof;
    uint64_t serial,blocked;
    unsigned reason;
    bool multiple,checkedWrites;
    uint8_t auditedTail;
    void *timer;

#ifdef HES_QUEUED_SCANOUT
    // WindowServer may submit N+1 before the display takes N. Keep up to
    // three distinct writers in the existing four PFN tables, including
    // proof. Leases always take priority. No descriptor, VM or client is
    // kept alive here. Only g.lock holders may change the candidate set.
    struct Prior { Buffer *frame; uint8_t audited; };
    Prior prior[2];
    bool manifestChecked;
    void forgetPrior(){prior[0]=prior[1]={};}
    void promote(){
        if(proof)return;
        for(auto &p:prior)if(p.frame){
            proof=p.frame;auditedTail=p.audited;p={};reason=Accepted;
            return;
        }
    }
    bool retained(const Buffer *b) const {
        return b==proof || b==prior[0].frame || b==prior[1].frame;
    }
    // Require every intervening command's actual writes to be disjoint.
    // Mixed jobs additionally need the same per-job audit as a single
    // proof. Gaps, wraparound, epoch changes and ambiguous writes fail shut.
    bool advancePrior(const Buffer *b,uint32_t fence,uint32_t epoch) const {
        return b && b->epoch==epoch && !b->ring && fence>b->fence &&
               b->disjointTail<8 && fence-b->fence==unsigned(b->disjointTail)+1;
    }
    void queueWriters(bool safe,bool mixed,uint32_t ring,uint32_t fence,uint32_t epoch){
        if(!safe || !manifestChecked || multiple || blocked || ring || !fence){
            forgetPrior();
            return;
        }
        for(auto &p:prior){
            if(!advancePrior(p.frame,fence,epoch)){p={};continue;}
            ++p.frame->disjointTail;
            if(mixed)++p.audited;
        }
        if(!draft || !advancePrior(proof,fence,epoch))return;
        ++proof->disjointTail;
        if(prior[0].frame)prior[1]=prior[0];
        prior[0]={proof,uint8_t(auditedTail+unsigned(mixed))};
    }
    // The lookup is a hint. The caller still validates epoch, history,
    // import isolation and the complete physical page set in claim().
    bool selectWriter(uint32_t fence,uint32_t epoch,unsigned n){
        if(!fence)return false;
        for(auto &p:prior){
            const auto *b=p.frame;
            if(!b || b->fence!=fence || b->epoch!=epoch || b->pages!=n || b->ring)continue;
            const Prior latest{proof,auditedTail};
            proof=p.frame;auditedTail=p.audited;p=latest;
            return true;
        }
        return false;
    }
#endif
    bool busy(uint64_t key) const {
        if(!(key&Tag))return false;
        for(const auto &b:pool)
            if(__atomic_load_n(&b.key,__ATOMIC_ACQUIRE)==key)return true;
        return false;
    }
    void begin(){
        draft=nullptr;multiple=checkedWrites=false;blocked=0;
#ifdef HES_QUEUED_SCANOUT
        manifestChecked=false;
#endif
    }
    // Called only after a complete resolved manifest has visited every
    // writable mapping. writer() invalidates the proof on ANY overlap.
    void checkedManifest(){
        checkedWrites=proof && !draft && !multiple && !blocked;
#ifdef HES_QUEUED_SCANOUT
        manifestChecked=!multiple && !blocked;
#endif
    }
    bool conflict(Buffer &b){
        b.requested=true;
        blocked=__atomic_load_n(&b.key,__ATOMIC_ACQUIRE);
        return false;
    }
    bool unknown(){
        proof=draft=nullptr;reason=NoWriter;
#ifdef HES_QUEUED_SCANOUT
        forgetPrior();
#endif
        for(auto *b:live)if(b)return conflict(*b);
        return true;
    }
    // The VM has already widened self-aliases and resolved cross-handle
    // aliases. Compare complete physical sets, including interior pages.
    template<class Memory>
    bool writer(const Memory &m,bool fullServerWrite){
        const bool eligible=fullServerWrite && fullWrite(m.bytes(),0,m.bytes()/4096) && m.imported();
        Buffer *hit=nullptr,*freeSlot=nullptr;
        uint8_t freeBit=0;
        if(eligible && !draft){
            // Like Baldur's pinned scanout cache, never replace the front,
            // pending or previous image. Verify every page on a cache hit.
            for(unsigned i=0;i<=Leases;++i){
                auto &b=pool[i];
                if(&b==live[0] || &b==live[1] || &b==live[2])continue;
                if(b.samePages(m)){hit=&b;break;}
#ifdef HES_QUEUED_SCANOUT
                if(retained(&b))continue;
#endif
                if(!freeSlot || (freeSlot->pages && !b.pages)){
                    freeSlot=&b;
                    freeBit=uint8_t(1u<<i);
                }
            }
#ifdef HES_QUEUED_SCANOUT
            // Prefer to evict an unclaimed older writer if all four tables
            // are occupied. Never evict a live or pending display lease.
            if(!hit && !freeSlot){
                freeSlot=prior[1].frame?prior[1].frame:prior[0].frame?prior[0].frame:proof;
                if(freeSlot)freeBit=freeSlot->bit;
            }
#endif
        }
        for(auto *b:live)if(b && !(hit && hit->separate(*b)) && b->overlaps(m))return conflict(*b);
#ifdef HES_QUEUED_SCANOUT
        for(auto &p:prior)if(auto *b=p.frame){
            if(b==hit || (!hit && b==freeSlot) || (!(hit && hit->separate(*b)) && b->overlaps(m)))p={};
        }
#endif
        if(proof && (proof==hit || (!(hit && hit->separate(*proof)) && proof->overlaps(m)))){
            proof=nullptr;reason=Changed;
        }
        if(!eligible)return true;
        if(m.holdsCpuLines(true) || m.quarantined()){reason=NotPublished;return true;}
        if(draft){multiple=true;reason=Alias;return true;}
        if(hit)draft=hit;
        else if(freeSlot){
            if(proof==freeSlot)proof=nullptr;
            freeSlot->bit=freeBit;
            if(freeSlot->capture(m))draft=freeSlot;
            else reason=NotExact;
        }
        // Only reuse the page index and actual negative overlap comparisons.
        // issued() still supplies a new fence, and claim() verifies all PTEs.
        if(draft){
            for(auto *b:live)if(b)draft->remember(*b);
            // All surviving proofs passed the same full alias test above.
            // capture() clears either side's relation on buffer replacement.
            if(proof)draft->remember(*proof);
#ifdef HES_QUEUED_SCANOUT
            for(auto &p:prior)if(p.frame)draft->remember(*p.frame);
#endif
        }
        return true;
    }
    // A partial alias in a different VM makes the global history advance
    // its unknown counter even for an independently audited application.
    // Keep this exception local to one writer and its exact ordered tail.
    // Both the per-import audit and the physical write walk must succeed.
    bool consecutive(uint32_t ring,uint32_t fence,uint32_t epoch) const {
        return checkedWrites && proof && !draft && !multiple && !blocked &&
               proof->epoch==epoch && proof->ring==ring &&
               fence>proof->fence && proof->disjointTail<8 &&
               fence-proof->fence==unsigned(proof->disjointTail)+1;
    }
    void issued(bool complete,uint32_t ring,uint32_t fence,uint32_t epoch,bool isolatedClient=false
#ifdef HES_QUEUED_SCANOUT
                ,bool ordered=false,bool auditedWriter=false
#endif
                ){
#ifdef HES_QUEUED_SCANOUT
        queueWriters(ordered && (complete || (isolatedClient && !draft)),
                     auditedWriter || !complete,ring,fence,epoch);
        manifestChecked=false;
#endif
        if(ring>=2 || !fence){
            proof=nullptr;reason=NoWriter;
        }else if(!complete){
            if(isolatedClient && ring==0 && consecutive(ring,fence,epoch)){
                ++proof->disjointTail;
                ++auditedTail;
            }else{
                proof=nullptr;reason=NoWriter;
            }
        }else if(draft && !multiple){
            proof=draft;
            proof->ring=ring;proof->fence=fence;proof->epoch=epoch;
            proof->disjointTail=0;
            auditedTail=0;
            reason=Accepted;
        }else if(consecutive(ring,fence,epoch)){
            // Keep a contiguous sequence, including read-only jobs. A
            // missing issue or a ring/epoch change can never bridge a gap.
            ++proof->disjointTail;
        }else if(auditedTail){
            proof=nullptr;reason=Changed;
        }
        if(!proof)auditedTail=0;
        checkedWrites=false;
        draft=nullptr;
#ifdef HES_QUEUED_SCANOUT
        promote();
#endif
    }
    bool matchesHistory(unsigned unknown,unsigned submitted) const {
        return proof && unknown==auditedTail &&
               (!auditedTail || (proof->ring==0 && auditedTail<=proof->disjointTail &&
                submitted>proof->fence && submitted-proof->fence==proof->disjointTail));
    }
    void resetProof(){
        proof=draft=nullptr;reason=Changed;auditedTail=0;
#ifdef HES_QUEUED_SCANOUT
        forgetPrior();
        manifestChecked=false;
#endif
        // A GPU reset is not a display release.
    }
    unsigned claim(unsigned slot,const uint64_t *ptes,unsigned n,uint32_t epoch,
                   uint32_t submitted,uint32_t retired,const uint32_t done[2],void *wake){
        if(!proof)return reason?reason:unsigned(NoWriter);
        if(slot>=Leases || live[slot] || !wake || (timer && timer!=wake))return Alias;
        if(epoch!=proof->epoch || !submitted || uint32_t(submitted-proof->fence)>8)return Changed;
        if(!done || int32_t(done[proof->ring]-proof->fence)<0)return InFlight;
        // Baldur's frame-fence reduction, using the physical comparisons
        // already made under the submit lock. The writer and every earlier
        // job must be retired. Never advance the real GPU or software fence.
        if(submitted!=retired && !(retired>=proof->fence && retired<submitted &&
                                   submitted-proof->fence==proof->disjointTail))return InFlight;
        if(!proof->matches(ptes,n))return NotExact;
        for(const auto *b:live)if(b && !proof->separate(*b)){
            for(unsigned i=0;i<n;++i)if(b->contains(proof->page[i]))return Alias;
        }
        if(++serial>=Tag)serial=1;
        proof->requested=false;
        timer=wake;
        __atomic_store_n(&proof->key,Tag|serial,__ATOMIC_RELEASE);
        live[slot]=proof;proof=nullptr;reason=NoWriter;auditedTail=0;
        return Accepted;
    }
    bool release(unsigned slot){
        if(slot>=Leases || !live[slot])return false;
        auto &b=*live[slot];
        live[slot]=nullptr;
        const bool wake=b.requested;
        __atomic_store_n(&b.key,uint64_t(0),__ATOMIC_RELEASE);
        if(!live[0] && !live[1] && !live[2])timer=nullptr;
        return wake;
    }
};
extern HesScanoutGuard hesScanout;
