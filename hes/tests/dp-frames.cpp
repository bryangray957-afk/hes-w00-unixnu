// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../dp/HesFrames.h"
#include <cassert>
#include <cstdio>
#include <vector>
using hesdp::Frames;
struct Smmu {
    std::vector<uint64_t> ptes=std::vector<uint64_t>(Frames::bytes/4096+2);
    bool stuck=false;
    unsigned syncs=0;
    void leaf(unsigned p,uint64_t pa){
        assert(p<Frames::bytes/4096);
        ptes[p+1]=pa;
    }
    bool publish(unsigned p,unsigned n){
        assert(n && p+n<=Frames::bytes/4096);
        ++syncs;return !stuck;
    }
};
int main(){
    constexpr uint64_t start=0x360000000ull;
    for(unsigned page:{4096u,16384u}){
        const auto source=[&](unsigned n,uint64_t &len){
            assert(!(n%(page/4096)));
            len=page;return start+n*8192;
        };
        Frames f{};
        Smmu io;
        for(unsigned k=0;k<=Frames::scratch;k++){
            auto full=Frames::limit(k);
            assert(!f.replace(io,k,full+1ull,source));
            assert(f.replace(io,k,full,source));
            for(unsigned i=0;i<full;i+=4096){
                auto pa=start+2ull*(i/page)*page+i%page;
                assert(io.ptes.at(Frames::offset(k)/4096+1+i/4096)==pa);
            }
            assert(!io.ptes.front() && !io.ptes.back());
            assert(f.valid(k,3840,2160,15360,false));
            assert(f.valid(k,3840,2160,30720,true)==(k<4));
            assert(!f.valid(k,3840,2160,15360,true));
            assert(!f.valid(k,3840,2160,32768,true));
        }
        const auto snap=io.ptes;
        f.showing=0;f.pending=3;
        assert(!f.replace(io,0,4096,source) && !f.replace(io,3,0,source));
        assert(!f.replace(io,5,0,source));
        assert(snap==io.ptes);
        assert(f.replace(io,1,16385,source) && f.mapped[1]==5);
        unsigned first=Frames::offset(1)/4096;
        for(unsigned i=first+5;i<Frames::offset(2)/4096;i++)assert(io.ptes[i+1]==0);
        assert(!f.replace(io,1,8192,[](unsigned i,uint64_t &len){len=4096;return i?(1ull<<40):start;}));
        assert(!f.mapped[1] && !io.ptes[first+1]);
        assert(!f.replace(io,1,8192,[](unsigned,uint64_t &len){len=512;return start;}));
        assert(!f.replace(io,1,8192,[](unsigned,uint64_t &len){len=0;return start;}));
        assert(!f.replace(io,1,8192,[](unsigned,uint64_t &len){len=4096;return start+1;}));
        io.stuck=true;
        assert(!f.replace(io,2,16384,source) && f.failed);
        assert(!f.valid(2,1280,720,5120,false));
        assert(!f.replace(io,2,0,source));
    }
    puts("HES DP 4K DMA / 4K+16K guest, 4 pinned RGBA16F / BGRA slots, stride, alias, stale PTE and timeout OK");
}
