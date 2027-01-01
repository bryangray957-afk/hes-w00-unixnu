// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HesTiming.h"
#include "../../iceland/package/dp/iceland_dp_link.h"

namespace hesdp {
// SM8850 route from UniXNU-baldur/BaldurDpScanout.inc, with Iceland's
// DP front-porch handling. CTL0, DSI, VIG and the panel DSCs are read-only.
struct Route {
    static constexpr unsigned ctl=0x21000, out=0x18e000, merge=0x166000;
    static constexpr unsigned dma(unsigned i){return 0x98000+(2+i)*0x9000;}
    static constexpr unsigned rec(unsigned i){return dma(i)+0x1000;}
    static constexpr unsigned lm(unsigned i){return 0x104000+(4+i)*0x8000;}
    static constexpr unsigned frame=out+0xac, flush=ctl+0x18;
    struct Word {uint32_t off,old,next;};
    Word words[128];
    unsigned used=0,width=0,height=0,rate=0;
    bool wide=false,held=false;
    unsigned clocks[2]{},oldIntf=0,oldMerge=0,total=0;
    static constexpr unsigned status=out+0x26c,line=out+0xb0;
    unsigned pipes() const {return wide?2:1;}
    unsigned dataBits() const {return (1u<<24)|(1u<<17)|(wide?1u<<25:0);}
    unsigned mask() const {
        return dataBits()|(1u<<10)|(1u<<31)|(wide?(1u<<20)|(1u<<23):0);
    }
    template<class IO> bool available(IO &io) const {
        for(unsigned c=0;c<6;c++){
            const unsigned b=0x20000+c*4096;
            const unsigned in=io.read(b+0xf4),layers=io.read(b+0x130);
            const unsigned p=io.read(b+0x12c)|io.read(b+0xfc),m=io.read(b+0xe4);
            if(in==~0u || layers==~0u || p==~0u || (in&~7u))return false;
            // HD224's primary route uses INTF1, sometimes also INTF2.
            if(!c && (!(in&2) || !(layers&3) || !(p&0x30000u)))return false;
            if((in&1) || (layers&(wide?48:16)) || (p&(wide?12:4)) ||
               (wide && (m&4)) || (c==1 && (in|layers|p|m)))return false;
        }
        const unsigned mux=io.read(out+0x25c);
        return !io.read(flush) && !io.read(out) && !(io.read(status)&1) &&
            mux!=~0u && (mux&15)==15 && io.read(out+4)!=~0u;
    }
    // As on Baldur, the CMN_CLK_CTRL force bits are held for the entire
    // DP route, including reads of saved configuration at teardown.
    template<class IO> bool release(IO &io){
        if(!held)return true;
        for(unsigned i=0;i<pipes();i++)io.write(dma(i),clocks[i]);
        for(unsigned i=0;i<pipes();i++)if(io.read(dma(i))!=clocks[i])return false;
        held=false;
        return true;
    }
    template<class IO> bool acquire(IO &io){
        if(held || !available(io))return false;
        oldIntf=io.read(ctl+0x110);
        oldMerge=wide?io.read(ctl+0x100):0;
        if(oldIntf>1 || (oldMerge&~4u))return false;
        for(unsigned i=0;i<pipes();i++){
            clocks[i]=io.read(dma(i));
            if(clocks[i]&1u)return false;
        }
        held=true;
        for(unsigned i=0;i<pipes();i++)io.write(dma(i),clocks[i]|1u);
        for(unsigned i=0;i<pipes();i++)if(io.read(dma(i))!=(clocks[i]|1u)){
            (void)release(io);return false;
        }
        return true;
    }
    template<class IO> bool prepare(IO &io,const iceland_dp_mode &m,bool split,uint32_t start){
        const unsigned w=m.hdisplay,h=m.vdisplay;
        const unsigned ht=w+m.hfp+m.hsync+m.hbp,vt=h+m.vfp+m.vsync+m.vbp;
        if(used || held || m.interlaced || m.hsync_neg>1 || m.vsync_neg>1 || !start || (start&4095) ||
           !hes_dp_mode_safe(w,h,ht,vt,m.hfp,m.vfp,m.hsync,m.vsync,m.pclk_khz,m.vrefresh_mhz) ||
           split!=hes_dp_wide(w,m.pclk_khz))return false;
        width=w;height=h;wide=split;rate=m.vrefresh_mhz;
        total=vt;
        if(!acquire(io))return false;
        bool ok=true;
        auto add=[&](unsigned off,unsigned val){
            if(used==sizeof(words)/sizeof(*words)){ok=false;return;}
            const unsigned found=io.read(off);
            // A QoS LUT may legitimately contain all ones. Ownership and
            // source clocks, not LUT payloads, establish a live aperture.
            words[used++]={off,found,val};
        };
        const unsigned part=w/pipes(),size=h<<16|part;
        for(unsigned i=0;i<pipes();++i){
            const unsigned d=dma(i),r=rec(i),v=0x2c000+0x9000*i,l=lm(i);
            add(d+0x10,0);
            for(unsigned j=0x28;j<=0x38;j+=4){
                const unsigned value=io.read(v+j);
                add(d+j,value);
            }
            add(r,0x236ff);add(r+4,0x03020001);add(r+8,1u<<31);
            add(r+0x14,size);add(r+0x18,i*part);
            add(r+0x1c,size);add(r+0x20,i*part);
            add(r+0x24,0);add(r+0x28,0);add(r+0x40,0);add(r+0x44,0);
            add(r+0x4c,start);add(r+0x50,0);add(r+0x54,0);add(r+0x58,0);
            add(r+0x5c,w*4);add(r+0x60,0);add(r+0x78,io.read(v+0x1078));
            const unsigned op=io.read(l);
            if(op==~0u)ok=false;
            add(l,(op&0x7fffffffu)|(i<<31));add(l+4,size);
            add(l+0x14,0xc0c0);add(l+0x1c,0);add(l+0x20,0);
            add(l+0x40,0x100);add(l+0x44,wide?0x0302:0xc002);add(l+0x48,0x03ff0000);
            for(unsigned j=1;j<11;j++)add(l+0x44+j*0x30,0xc0c0);
        }
        if(wide){
            add(merge,0);add(merge+4,3);
            add(ctl+0xe4,4);
        }
        const unsigned hp=ht/pipes(),hs=m.hsync/pipes();
        const unsigned x=wide?hp-part:m.hbp+m.hsync,y=wide?vt-h:m.vbp+m.vsync;
        const unsigned dh=(x+part-1)<<16|x,vs=y*hp+x;
        const unsigned ve=(y+h)*hp-1-(wide?0:m.hfp);
        const unsigned lines=y<24?(m.vfp<24-y?m.vfp:24-y):0;
        const unsigned fetch=(!wide && lines)?(vt-lines)*hp+1:0;
        add(out+8,(hp<<16)|hs);add(out+0xc,vt*hp);add(out+0x14,m.vsync*hp);
        add(out+0x3c,dh);add(out+0x1c,vs);add(out+0x24,ve);
        add(out+0x40,dh);add(out+0x2c,vs);add(out+0x34,vs+h*hp-1);
        add(out+0x44,0);add(out+0x48,0xff);add(out+0x4c,0);
        add(out+0x50,unsigned(m.vsync_neg)<<1|m.hsync_neg);add(out+0xa8,3);
        if(fetch)add(out+0x170,fetch);
        add(out+4,(io.read(out+4)&0x7fffffffu)|(3u<<29)|(fetch?1u<<31:0));
        add(out+0x90,0x213f);add(out+0x60,wide?0x11:0x10);add(out+0x64,dh);add(out+0x68,0);
        add(out+0x25c,(io.read(out+0x25c)&~15u)|4);
        add(ctl+0x14,0xf0000000);add(ctl+0xf4,1);
        add(ctl+0xfc,wide?12:4);add(ctl+0x12c,wide?12:4);add(ctl+0x130,wide?48:16);
        if(!ok || !available(io)){used=0;(void)release(io);return false;}
        return true;
    }
    template<class IO> void commit(IO &io){
        if(wide)io.write(ctl+0x100,4);
        io.write(ctl+0x110,1);
        io.write(flush,mask());
    }
    template<class IO> void start(IO &io){
        for(unsigned i=0;i<used;++i)io.write(words[i].off,words[i].next);
        commit(io);
        io.write(out,1);
    }
    template<class IO> bool restore(IO &io){
        if(!held || !used || io.read(out) || (io.read(status)&1) || io.read(flush))return false;
        for(unsigned i=used;i;i--){
            const Word &v=words[i-1];io.write(v.off,v.old);
        }
        if(!available(io))return false;
        // A disconnected CTL needs START for the final flush. No timing
        // engine or pixel payload is restarted by this command.
        commit(io);
        io.write(ctl+0x1c,1);
        for(unsigned i=0;i<50 && io.read(flush);i++)io.sleep(1);
        if(!available(io))return false;
        io.write(ctl+0x110,oldIntf);
        if(wide)io.write(ctl+0x100,oldMerge);
        if(io.read(ctl+0x110)!=oldIntf || (wide && io.read(ctl+0x100)!=oldMerge))return false;
        for(unsigned i=0;i<used;i++)if(io.read(words[i].off)!=words[i].old)return false;
        used=0;
        return release(io);
    }
    template<class IO> bool current(IO &io,unsigned base) const {
        if(!base || io.read(flush))return false;
        for(unsigned i=0;i<pipes();++i)
            if(io.read(rec(i)+0x64)!=base)return false;
        return true;
    }
    template<class IO> bool safeLine(IO &io) const {
        if(!wide)return true;
        const unsigned n=io.read(line);
        return n>=8 && n<total-24;
    }
    template<class IO> bool active(IO &io) const {
        return held && used && io.read(out)==1 && (io.read(out+0x25c)&15)==4 &&
            io.read(ctl+0xf4)==1 && io.read(ctl+0xfc)==(wide?12u:4u) &&
            io.read(ctl+0x12c)==(wide?12u:4u) && io.read(ctl+0x130)==(wide?48u:16u) &&
            (!wide || (io.read(ctl+0xe4)==4 && io.read(merge+4)==3));
    }
    template<class IO> void flip(IO &io,uint32_t base,unsigned stride,bool fp16){
        for(unsigned i=0;i<pipes();++i){
            const unsigned r=rec(i);
            // Same RGBA16Float packing as HES VIG scanout. No CPU conversion.
            io.write(r,fp16?0x23fff:0x236ff);
            io.write(r+4,fp16?0x03010002:0x03020001);
            io.write(r+0x5c,stride);
            io.write(r+0x4c,base);
        }
        io.write(flush,dataBits());
    }
    template<class IO> bool latched(IO &io,unsigned before,unsigned base) const {
        return io.read(frame)!=before && current(io,base);
    }
};
}
