// SPDX-License-Identifier: MIT
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <array>
#include <CommonCrypto/CommonDigest.h>
extern "C" {
#include <corecrypto/ccsha2.h>
}
#include "root_verify.h"

using R=hesufs::RootVerify;
alignas(4096) static unsigned char data[16384+64];
static unsigned long long nanos(){return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);}

int main(int argc,char **argv){
    if(argc!=2)return 1;
    unsigned seed=123;
    R r{},fallback{};
    unsigned replies=0,refs=0;
    auto ref=[&](const unsigned char *src,const unsigned char *want,unsigned bytes){
        ++refs;
        unsigned char out[32];
        CC_SHA256(src,bytes,out);
        return !memcmp(out,want,32);
    };
    auto report=[&](unsigned,bool){++replies;};
    auto have=[](){return true;};
    auto missing=[](){return false;};
    for(unsigned n:{4096u,16384u}){
        unsigned char hash[32];
        for(unsigned i=0;i<96;++i){
            for(unsigned j=0;j<n+64;++j){
                seed=1664525*seed+1013904223;
                data[j]=!i?0:(i==1?255:seed>>24);
            }
            const auto p=data+(i&63);
            CC_SHA256(p,n,hash);
            hash[i%32]^=1;
            assert(!r.matches(p,hash,n,ref,have,report));
            if(i==0)assert(r.mode[n==16384]==R::Unknown);
            hash[i%32]^=1;
            assert(r.matches(p,hash,n,ref,have,report));
            assert(r.mode[n==16384]==R::Accelerated);
            auto before=refs;
            assert(fallback.matches(p,hash,n,ref,missing,report));
            assert(fallback.mode[n==16384]==R::Portable && refs==before+1);
            data[(i&63)+n-1]^=1;
            assert(!r.matches(p,hash,n,ref,have,report));
        }
    }
    assert(replies==4 && refs==196);
    unsigned char hash[32];
    CC_SHA256(data,512,hash);
    assert(r.matches(data,hash,512,ref,have,report) && replies==4 && refs==197);
    R rejected{};
    hash[0]^=1;
    auto mock=[](const unsigned char *,const unsigned char *,unsigned){return true;};
    assert(rejected.matches(data,hash,4096,mock,have,report));
    assert(rejected.mode[0]==R::Portable && !rejected.matches(data,hash,4096,ref,have,report));
    puts("XNU ARM64 and reference SHA-256 agree on 192 pages and tables, corruption and feature fallback OK");
    if(strcmp(argv[1],"--timing"))return 0;
    CC_SHA256(data,4096,hash);
    constexpr unsigned loops=8192;
    for(bool arm:{false,true}){
        unsigned char out[32];
        const auto begin=nanos();
        for(unsigned i=0;i<loops;++i){
            if(arm)R::armDigest(data,4096,out);
            else{
                ccdigest_ctx_decl(CCSHA256_STATE_SIZE,CCSHA256_BLOCK_SIZE,ctx);
                ccdigest_init(&ccsha256_ltc_di,ctx);
                ccdigest_update(&ccsha256_ltc_di,ctx,4096,data);
                ccdigest_final(&ccsha256_ltc_di,ctx,out);
            }
            assert(!memcmp(out,hash,32));
        }
        const double ns=double(nanos()-begin)/loops;
        printf("Host XNU %s, %.3f us per 4 KiB, %.2f MiB/s\n",arm?"ARM64":"C",ns/1e3,1e9/ns/256);
    }
}
