// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../dp/HesRoute.h"
#include <cassert>
#include <cstdio>
#include <map>
#include <vector>
using R=hesdp::Route;
struct Model {
    std::map<unsigned,unsigned> regs;
    std::vector<unsigned> writes;
    unsigned refuses=~0u;
    void sleep(unsigned) {}
    Model(){
        regs[R::out+0x25c]=0x10f;
        regs[0x200f4]=2;
        regs[0x20130]=3;
        regs[0x2012c]=regs[0x200fc]=0x30000;
    }
    unsigned read(unsigned off){return regs.count(off)?regs.at(off):0;}
    void write(unsigned off,unsigned value){
        bool ok=(off>=R::ctl && off<R::ctl+4096) || (off>=R::out && off<R::out+0x260) ||
                off==R::merge || off==R::merge+4;
        for(unsigned i=0;i<2;i++)
            ok|=(off>=R::dma(i) && off<=R::rec(i)+0x78) || (off>=R::lm(i) && off<R::lm(i)+0x240);
        assert(ok && !(off&3));
        writes.push_back(off);
        if(off==refuses)return;
        if(off==R::ctl+0x1c && value && !read(R::out)){
            regs[R::flush]=0;
            return;
        }
        regs[off]=value;
    }
};
int main(){
    const iceland_dp_mode list[]={
        {74250,60000,1280,110,40,220,720,5,5,20,0,0,0,0},
        {148500,60000,1920,88,44,148,1080,4,5,36,0,0,0,0},
        {241500,59950,2560,48,32,80,1440,3,5,33,0,1,0,0},
        {593407,59940,3840,176,88,296,2160,8,10,72,0,0,0,0},
        {296703,29970,3840,176,88,296,2160,8,10,72,0,0,0,0},
        {594000,60000,3840,176,88,296,2160,8,10,72,0,0,0,0},
        {297000,30000,3840,176,88,296,2160,8,10,72,0,0,0,0},
        {533250,59996,3840,48,32,80,2160,3,5,54,0,1,0,0},
    };
    constexpr unsigned base=0x8c000000;
    for(auto m:list){
        m.vrefresh_mhz=uint64_t(m.pclk_khz)*1000000/((m.hdisplay+m.hfp+m.hsync+m.hbp)*(m.vdisplay+m.vfp+m.vsync+m.vbp));
        const bool wide=m.hdisplay>2560;
        Model io;
        io.regs[0x2c028]=~0u;
        io.regs[R::dma(0)+0x28]=~0u;
        auto before=io;
        R r{};
        assert(!r.prepare(io,m,!wide,base));
        assert(!r.prepare(io,m,wide,base+4));
        auto failed=m;failed.interlaced=1;
        assert(!r.prepare(io,failed,wide,base));
        failed=m;failed.pclk_khz=675001;
        assert(!r.prepare(io,failed,wide,base));
        assert(r.prepare(io,m,wide,base));
        assert(io.writes.size()==r.pipes() && r.used<=128 && r.held);
        for(unsigned i=0;i<r.pipes();i++)assert(io.read(R::dma(i))==1);
        for(unsigned n:{0u,7u,8u,r.total-25,r.total-24,r.total-1}){
            io.regs[R::line]=n;
            assert(r.safeLine(io)==(!wide || (n>=8 && n<r.total-24)));
        }
        r.start(io);
        assert(r.active(io));
        assert(io.read(R::out+0x60)==(wide?17u:16u));
        assert(io.read(R::ctl+0x130)==(wide?48u:16u));
        assert(io.read(R::rec(0)+0x14)==((unsigned(m.vdisplay)<<16)|(m.hdisplay/r.pipes())));
        if(wide){
            assert(io.read(R::merge+4)==3 && io.read(R::rec(1)+0x18)==m.hdisplay/2u);
            assert(io.read(R::lm(1)+0x44)==0x0302);
        }else assert(!io.read(R::merge+4));
        r.flip(io,base+0x2000000,m.hdisplay*8,true);
        assert(io.read(R::rec(0))==0x23fff);
        io.regs[R::frame]=8;
        assert(!r.latched(io,7,base+0x2000000));
        io.regs[R::flush]=0;
        for(unsigned i=0;i<r.pipes();i++){
            assert(!r.latched(io,7,base+0x2000000));
            io.regs[R::rec(i)+0x64]=base+0x2000000;
        }
        assert(!r.latched(io,8,base+0x2000000) && r.latched(io,7,base+0x2000000));
        io.write(R::out,0);
        io.regs[R::status]=1;
        assert(!r.restore(io) && r.held);
        io.regs[R::status]=0;
        assert(r.restore(io) && !r.held && !r.used && !io.read(R::flush));
        for(unsigned i=0;i<r.pipes();i++){
            Model busy;
            busy.regs[R::dma(i)]=1;
            assert(!r.prepare(busy,m,wide,base) && busy.writes.empty());
            busy.regs[R::dma(i)]=0;
            busy.refuses=R::dma(i);
            assert(!r.prepare(busy,m,wide,base) && !r.held);
            assert(!busy.read(R::dma(0)));
        }
        for(auto off:io.writes)
            if(off!=R::flush && off!=R::ctl+0x110 && off!=R::ctl+0x100)
                assert(io.read(off)==before.read(off));
        for(unsigned ctl=0;ctl<6;++ctl){
            for(unsigned off:{0xf4,0x130,0x12c,0xfc,0xe4}){
                if(!wide && off==0xe4)continue;
                Model busy;
                busy.regs[0x20000+4096*ctl+off]=off==0xf4?1:off==0x130?16:4;
                assert(!r.prepare(busy,m,wide,base) && busy.writes.empty());
            }
        }
    }
    puts("HES DP CTL1, DMA2/3, LM4/5, INTF0, 720p/1080p/QHD/UHD, split latch, DSI isolation and undo OK");
}
