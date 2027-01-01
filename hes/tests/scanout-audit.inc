// Use the production import index and page walker with host memory allocation.
#include <cstring>
#include "HesScanoutAudit.h"
struct NativeAdrenoPhysicalSpan { uint64_t physical,bytes; };
struct NativeAdrenoWriteTarget { uint64_t first_pa,mid_pa,last_pa,byte_len; };
class NativeAdrenoMemory {
public:
    NativeAdrenoPhysicalSpan span;
    bool imported() const {return true;}
    unsigned spanCount() const {return 1;}
    const NativeAdrenoPhysicalSpan *spans() const {return &span;}
    uint64_t bytes() const {return span.bytes;}
};
struct NativeAdrenoVm {
    static bool extractSurfaceTarget(const NativeAdrenoMemory *m,NativeAdrenoWriteTarget *t){
        const auto a=m->span.physical,n=m->bytes();
        *t={a,a+((n>>13)<<12),a+n-4096,n};
        return n && !(n%4096);
    }
};
#define IONewData(T,n) new T[n]
#define IODeleteData(p,T,n) do { (void)(n);delete[] (p); } while(0)
#include "import-index.inc"
#undef IODeleteData
#undef IONewData
struct TestSubmit {
    NativeAdrenoGlobalImportIndex imports;
    bool hasPartialImportedAlias()const{return imports.hasPartialAlias();}
    auto auditScanoutPages(const NativeAdrenoScanoutSurface &s,const uint64_t *ptes)const{
        assert(!s.mapping && !s.iova);
        return imports.auditScanoutPages(s,ptes);
    }
};
static void checkScanoutAudit(){
    static HesScanoutAudit audit{};
    static HesScanoutGuard guard{};
    for(unsigned count:{HesScanoutGuard::Pages,HesScanoutGuard::BgraPages}){
        TestSubmit s{};
        NativeAdrenoMemory image{{0x40000000ull,count*4096ull}},other{{0x30000000ull,8192}},
            sub{{other.span.physical+4096,4096}},inside{{image.span.physical+51*4096,4096}};
        auto &b=guard.pool[0];
        assert(b.capture(image));
        guard.draft=&b;
        NativeAdrenoWriteTarget target[2]{};
        NativeAdrenoVm::extractSurfaceTarget(&image,target);
        audit.importsChanged();s.imports.trackMap(&image);
        assert(!audit.writer(guard,s,target,1));
        audit.importsChanged();s.imports.trackMap(&other);
        audit.importsChanged();s.imports.trackMap(&sub);
        assert(s.hasPartialImportedAlias() && audit.writer(guard,s,target,1)==target);
        auto before=audit.reused;
        assert(audit.isolated(b,s) && audit.reused==before+1);
        target[1]=target[0];
        assert(!audit.writer(guard,s,target,2));
        guard.multiple=true;
        assert(!audit.writer(guard,s,target,1));
        guard.multiple=false;
        ++target[0].mid_pa;
        assert(!audit.writer(guard,s,target,1));
        --target[0].mid_pa;
        b.page[51]|=1u<<24;
        assert(!audit.isolated(b,s));
        b.page[51]&=0xffffff;
        assert(audit.isolated(b,s));
#ifdef HES_QUEUED_SCANOUT
        guard.begin();guard.proof=&b;
        b.fence=13;b.epoch=7;b.ring=0;b.disjointTail=0;
        const auto tail=[&](){return audit.retainedIsolated(guard,s,14,7,false);};
        assert(!tail());
        guard.checkedManifest();
        assert(tail() && !audit.retainedIsolated(guard,s,15,7,false));
        assert(!audit.retainedIsolated(guard,s,14,6,false));
        assert(!audit.retainedIsolated(guard,s,14,7,true));
        guard.blocked=1;assert(!tail());guard.blocked=0;
        // The proof and both retained frames each have a full page list.
        for(unsigned i=0;i<2;++i){
            guard.pool[i+1]=b;
            guard.prior[i]={&guard.pool[i+1],0};
        }
        assert(tail());
        ++guard.prior[1].frame->epoch;
        assert(!tail()); // Last slot still goes through the full audit.
        guard.forgetPrior();
        guard.multiple=true;assert(!tail());guard.multiple=false;
        b.ring=1;assert(!tail());b.ring=0;
        guard.issued(false,0,14,7,tail(),true,false);
        assert(guard.proof==&b && guard.matchesHistory(1,14) && !guard.matchesHistory(0,14));
        guard.begin();guard.checkedManifest();
        assert(audit.retainedIsolated(guard,s,15,7,false));
        guard.draft=&b;guard.proof=nullptr;
        assert(!audit.retainedIsolated(guard,s,15,7,true));
#endif
        // A new overlapping mapping between submit and claim must veto.
        audit.importsChanged();s.imports.trackMap(&inside);
        assert(!audit.isolated(b,s) && !audit.writer(guard,s,target,1));
#ifdef HES_QUEUED_SCANOUT
        guard.begin();guard.proof=&b;guard.checkedManifest();
        assert(!audit.retainedIsolated(guard,s,15,7,false));
        guard.resetProof();
#endif
        audit.importsChanged();s.imports.trackUnmap(&inside);
        assert(!audit.isolated(b,s)); // the native sticky mixed flag remains
        audit.importsChanged();s.imports.trackUnmap(&image);
        audit.importsChanged();s.imports.trackMap(&image);
        assert(audit.isolated(b,s));
        NativeAdrenoMemory invalid{{1,4096}};
        audit.importsChanged();s.imports.trackMap(&invalid);
        assert(s.imports.degraded() && !audit.isolated(b,s));
    }
}
