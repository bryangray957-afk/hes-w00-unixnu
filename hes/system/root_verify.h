// SPDX-License-Identifier: MIT
#pragma once
// Both implementations are already present in the XNU build. Keep the
// provider and the global descriptor intact. Only system page verification
// uses the local descriptor. Do not change the pin format or digest length.
extern "C" void AccelerateCrypto_SHA256_compress(ccdigest_state_t, size_t, const void *);
namespace hesufs {
struct RootVerify {
    enum { Unknown=0, Portable=1, Accelerated=2 };
    unsigned mode[2]{};
    static void armDigest(const unsigned char *src,unsigned bytes,unsigned char *digest){
        auto info=ccsha256_ltc_di;
        info.compress=AccelerateCrypto_SHA256_compress;
        ccdigest_ctx_decl(CCSHA256_STATE_SIZE,CCSHA256_BLOCK_SIZE,ctx);
        ccdigest_init(&info,ctx);
        ccdigest_update(&info,ctx,bytes,src);
        ccdigest_final(&info,ctx,digest);
    }
    // The first verified table and the first verified page must each agree
    // with the original SHA256 API. A bad input cannot enable the fast path.
    // Never block the page-in path behind a second verifier.
    template <class Check,class Feature,class Report>
    bool matches(const unsigned char *src,const unsigned char *want,unsigned bytes,
                 Check reference,Feature hasSha2,Report report){
        if(bytes!=4096 && bytes!=16384)return reference(src,want,bytes);
        unsigned *cell=&mode[bytes==16384];
        unsigned state=__atomic_load_n(cell,__ATOMIC_ACQUIRE);
        if(state==Portable)return reference(src,want,bytes);
        unsigned char digest[32];
        if(state==Accelerated){
            armDigest(src,bytes,digest);
            return !memcmp(digest,want,sizeof digest);
        }
        if(!reference(src,want,bytes))return false;
        unsigned next=Portable;
        if(hasSha2()){
            armDigest(src,bytes,digest);
            if(!memcmp(digest,want,sizeof digest))next=Accelerated;
        }
        unsigned expected=Unknown;
        if(__atomic_compare_exchange_n(cell,&expected,next,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED))
            report(bytes,next==Accelerated);
        return true;
    }
};
} // namespace hesufs
