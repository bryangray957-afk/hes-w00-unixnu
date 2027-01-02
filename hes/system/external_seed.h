#pragma once
#include <stdint.h>
#include <string.h>
#include "HesUnixnuBase.h"
namespace hesext {
#ifdef HES_M6_WIFI
// Defined only by the generated NativeRamBlock translation unit. The
// loader pages are released before the network service can request them.
constexpr unsigned profileAt=104, profileSize=101;
static uint8_t bootProfile[profileSize];
static bool profileReady;
extern "C" bool hes_read_saved_wifi(uint8_t *,unsigned);
extern "C" bool hes_read_saved_wifi(uint8_t *dst,unsigned n){
    if(!dst || n!=profileSize || !__atomic_load_n(&profileReady,__ATOMIC_ACQUIRE))return false;
    memcpy(dst,bootProfile,n);
    return true;
}
#endif
constexpr uint64_t offset=20ULL<<30, limit=128ULL<<20;
constexpr uint64_t start=heslba::base+offset/4096, stop=start+limit/4096;
// One UCD page and one reserved exit page share this 64 KiB mapping.
constexpr unsigned maxPages=14;
static_assert((maxPages+2)*4096==65536,"HES retained slot");
inline bool extent(uint64_t block,unsigned count){
    return count && count<=maxPages && block>=start && block<stop && count<=stop-block;
}
inline uint64_t number(const uint8_t *p){uint64_t n;memcpy(&n,p,8);return n;}
inline uint64_t length(const uint8_t *p,uint64_t size){
    if(!p || size!=4144 || memcmp(p,"DBRDISK1",8) || number(p+8)!=((4096ULL<<32)|1) ||
       number(p+16)!=(1ULL<<34) || number(p+24)!=1 || number(p+32)!=0 || number(p+40)!=4096 ||
       memcmp(p+48,"HESEXT01",8) || number(p+56)!=offset)return 0;
    uint64_t n=number(p+64);
    return n>=4096 && n<=limit?n:0;
}
template<class Read,class Hash>
bool load(const uint8_t *stub,uint64_t size,uint8_t *out,uint64_t capacity,Read read,Hash hash,
          unsigned pages=8){
    uint64_t n=length(stub,size);
    if(!pages || pages>maxPages || !n || !out || capacity!=((n+4095)&~4095ULL))return false;
    for(uint64_t i=0;i<capacity/4096;){
        unsigned count=capacity/4096-i>pages?pages:unsigned(capacity/4096-i);
        if(!extent(start+i,count) || !read(start+i,count,out+i*4096))return false;
        i+=count;
    }
    for(uint64_t i=n;i<capacity;i++)if(out[i])return false;
    uint8_t digest[32];
    hash(out,n,digest);
    return !memcmp(stub+72,digest,32);
}
}
