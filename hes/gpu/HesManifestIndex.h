#pragma once
#include <stdint.h>
#include <stddef.h>

// The VM still checks each candidate's full handle, access, CPU tag and
// bounds. Reverse insertion preserves caller order including duplicate BOs.
struct HesManifestIndex {
    static constexpr unsigned Capacity=NativeAdrenoAbiMaxManifestFlexAccesses;
    static_assert(Capacity<255,"one-byte manifest index");
    uint8_t heads[64],links[Capacity];
    bool indexed;

    static unsigned bucket(uint64_t h){
        const uint32_t v=uint32_t(h)^uint32_t(h>>32);
        return (v*2654435761u)>>26;
    }
    HesManifestIndex():indexed(false){}
    explicit HesManifestIndex(const NativeAdrenoSubmitManifest &m,size_t mappings) {reset(m,mappings);}
    void reset(const NativeAdrenoSubmitManifest &m,size_t mappings){
        indexed=m.count>=4 && m.count<=Capacity && mappings>=4;
        if(!indexed)return;
        __builtin_memset(heads,255,sizeof heads);
        for(unsigned i=m.count;i;){
            --i;
            const unsigned b=bucket(m.entries[i].vm_handle);
            links[i]=heads[b];
            heads[b]=uint8_t(i);
        }
    }
    unsigned first(uint64_t handle)const{return indexed?heads[bucket(handle)]:0;}
    unsigned next(unsigned i)const{return indexed?links[i]:i+1;}
};
