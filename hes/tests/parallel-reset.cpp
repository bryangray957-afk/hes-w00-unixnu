// SPDX-License-Identifier: MIT
#include "../gpu/HesParallelReset.h"
#include <cassert>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <time.h>

static void bounds(){
    constexpr size_t page=4096,limit=HesParallelReset::limit;
    void *arena=nullptr;
    assert(posix_memalign(&arena,page,limit+page*3)==0);
    auto *base=static_cast<unsigned char *>(arena);
    for(size_t len:{0ul,1ul,page-1,page,(4ul<<20)-1,4ul<<20,(4ul<<20)+1,
                    (8ul<<20)-1,8ul<<20,(8ul<<20)+1,26542080ul,27131904ul,limit,limit+1}){
        for(size_t offset:{0ul,1ul}){
            auto *clear=base+page+offset;
            memset(base,0xab,len+page*2+offset);
            HesParallelReset::run(clear,len,true);
            for(size_t i=0;i<page;i++)assert(clear[-1-int(i)]==0xab && clear[len+i]==0xab);
            for(size_t i=0;i<len;i++)assert(!clear[i]);
        }
    }
    free(arena);
    puts("A840 aligned and unaligned reset guards and zero coverage OK");
}
static void compare(){
    constexpr size_t len=26542080;
    void *arena=nullptr;
    assert(posix_memalign(&arena,4096,len)==0);
    double times[2][32]{};
    for(int r=0;r<36;r++){
        for(unsigned i=0;i<2;i++){
            const unsigned parts=i^(r&1);
            memset(arena,0xab,len);
            const auto start=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
            HesParallelReset::run(arena,len,parts!=0);
            const auto elapsed=clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-start;
            if(r>=4)times[parts][r-4]=elapsed/1e6;
            volatile unsigned char *p=static_cast<unsigned char *>(arena);
            for(size_t n=0;n<len;n+=4096)assert(p[n]==0);
        }
    }
    for(auto &series:times)std::sort(series,series+32);
    printf("Host only, 2304x1440 FP16 pixels, 32 pairs, serial/split p50 %.3f/%.3f ms, p95 %.3f/%.3f ms\n",
           (times[0][15]+times[0][16])/2,(times[1][15]+times[1][16])/2,times[0][30],times[1][30]);
    free(arena);
}
int main(int argc,char **){
    if(argc>1)compare();
    else bounds();
}
