#pragma once
#include <stdint.h>
namespace hesufs {
// HES-W00 only. No reset or reclamation of an existing ITS. Every table
// occupies a separate 64 KiB block. Once exposed to an enabled LPI
// target or ITS it stays wired until reboot, even on a late failure.
struct CanoeIts {
    static constexpr uint64_t valid=1ull<<63, block=65536, bytes=7*block;
    static constexpr unsigned translator=0x17050040, device=0x60;
    unsigned stage=0,detail=0;
    // For stage 5, detail 3/6 only. Preserve the two CTLR bits on both
    // sides of the enable and the intervening states, not a register dump.
    unsigned ctlTrace=0;
    static constexpr unsigned enable=1, rwp=8;
    static unsigned bits(unsigned v){return (v&enable)|((v&rwp)>>2);}
    template<class Bus> bool enableLpis(Bus &b,unsigned r){
        unsigned ctl=b.get32(r,0),first=bits(ctl),seen=first,waits=0;
        bool wrote=false;
        // Never take over an enabled redistributor. Give a pending write
        // the same bounded budget as enable confirmation, shared by both.
        while(waits<1000){
            if(!wrote && (ctl&enable))break;
            if(!wrote && !(ctl&rwp)){
                // Even a lost enable acknowledgement can mean a live
                // hardware reference. Do not unpin those physical pages.
                committed=true;
                b.put32(r,0,ctl|enable);
                wrote=true;
            }else b.pause();
            ++waits;
            ctl=b.get32(r,0);
            seen|=bits(ctl);
            if(wrote && (ctl&(enable|rwp))==enable)return true;
        }
        ctlTrace=(0xdu<<17)|(unsigned(wrote)<<16)|(first<<14)|
                 (bits(ctl)<<12)|(seen<<10)|waits;
        return false;
    }
    // GICv3 BASER Shareability is not an Arm page-table SH field.
    // 01 = Inner Shareable, 00 = Non-shareable, 11 is reserved.
    static constexpr uint64_t inner=1ull<<10,shareMask=3ull<<10,ptz=1ull<<62;
    struct Saved { unsigned r,off;uint64_t old; };
    Saved saved[7]{};
    unsigned changed=0;
    bool allocated=false,committed=false;
    template<class Bus> void remember(Bus &b,unsigned r,unsigned off){
        saved[changed++]={r,off,b.get(r,off)};
    }
    // Check memory attributes as well as address, length and Valid. A
    // non-shareable-only implementation must accept explicit nC. All tables
    // are zeroed and cleaned before any base is programmed. PTZ is a hint
    // for the new, empty pending tables and need not read back as one.
    template<class Bus> static bool base(Bus &b,unsigned r,unsigned off,uint64_t value){
        const bool queue=!r && off==0x80;
        const uint64_t mask=r?(off==0x70?0x000ffffffffff01full:0x000fffffffff0000ull):
            queue?(valid|0x000ffffffffff0ffull):(valid|(1ull<<62)|0x0000fffffffff3ffull);
        const unsigned shift=r?7:59;
        const uint64_t cache=7ull<<shift,attrs=cache|shareMask;
        const uint64_t hint=r && off==0x78?ptz:0;
        b.put(r,off,value|hint|inner|cache);
        uint64_t back=b.get(r,off);
        if((back&mask)!=value)return false;
        if((back&attrs)==(inner|cache))return true;
        if(back&shareMask)return false;
        // Change CBASER/BASER attributes only while Valid is clear.
        if(!r){
            b.put(r,off,back&~valid);
            if(b.get(r,off)&valid)return false;
        }
        b.put(r,off,value|hint|(1ull<<shift));
        back=b.get(r,off);
        return (back&(mask|attrs))==(value|(1ull<<shift));
    }
    template<class Bus> static bool idle(Bus &b){
        return (b.get32(0,0)&0x80000001u)==0x80000000u &&
               !(b.get32(1,0)&9) && !(b.get32(2,0)&9);
    }
    template<class Bus> void unwind(Bus &b){
        if(!allocated || committed)return;
        if(changed && !idle(b))return;
        bool safe=true;
        while(changed){
            const auto &s=saved[--changed];
            if(!idle(b))return;
            if(!s.r){
                // The original ITS was quiescent, with every Valid bit clear.
                b.put(0,s.off,s.old&~valid);
                if(b.get(0,s.off)&valid)safe=false;
            }else{
                b.put(s.r,s.off,s.old&~ptz);
                const uint64_t mask=s.off==0x70?0x000ffffffffff000ull:0x000fffffffff0000ull;
                const uint64_t pa=b.get(s.r,s.off)&mask;
                if(pa>=b.pa && pa-b.pa<bytes)safe=false;
            }
        }
        if(safe && idle(b)){b.releaseTables();allocated=false;}
    }
    template<class Bus> bool setup(Bus &b){
        if(allocated || committed)return false;
        if(configure(b))return true;
        unwind(b);
        return false;
    }
private:
    template<class Bus> bool configure(Bus &b){
        stage=1;detail=0;ctlTrace=0;
        unsigned ctl=b.get32(0,0);
        uint64_t type=b.get(0,8);
        if((ctl&0x80000001u)!=0x80000000u || !(type&1) ||
           ((type>>13)&31)<6 || (b.get(0,0x80)&valid) ||
           b.get(0,0x88) || b.get(0,0x90))return false;
        unsigned tables[2]{};
        for(unsigned i=0;i<8;i++){
            unsigned off=0x100+8*i;
            uint64_t reg=b.get(0,off);
            if(reg&valid)return false;
            unsigned kind=(reg>>56)&7;
            if(kind==1 || kind==4){
                if(tables[kind==4])return false;
                tables[kind==4]=off;
            }
        }
        if(!tables[0] || (!tables[1] && ((type>>24)&255)<2))return false;
        stage=2;
        const unsigned typer=b.distributorType();
        unsigned idbits=(typer>>19)&31; // encoded as number of bits minus one
        if(typer==~0u || !(typer&(1u<<17)) || idbits<13)return false;
        if(idbits>15)idbits=15; // property block covers INTIDs through 65535
        if(!b.frames())return false;
        uint64_t target[2]{};
        for(unsigned q=0;q<2;q++){
            uint64_t t=b.get(q+1,8);
            if(!(t&1) || (t>>32)!=((4u+q)<<8) || (b.get32(q+1,0)&9) ||
               (b.get32(q+1,0x14)&6))return false;
            target[q]=type&(1<<19)?b.redist[q]:(t&0xffff00)<<8;
        }
        stage=3;
        if(!b.allocate())return false;
        allocated=true;
        if(!b.pa || (b.pa&65535) || b.pa>(1ull<<40)-bytes)return false;
        // 0 device, 1 collection, 2 command queue, 3 ITT, 4 properties,
        // 5/6 pending. Group 1, priority 0xa0, enabled only for 8192/8193.
        uint64_t *cmd=b.data+2*block/8;
        b.data[4*block/8]=0xa3a3;
        unsigned n=0;
        auto emit=[&](uint64_t op,uint64_t a,uint64_t c){
            cmd[n++]=op;cmd[n++]=a;cmd[n++]=c;cmd[n++]=0;
        };
        for(unsigned q=0;q<2;q++){
            emit(9,0,valid|target[q]|q); // MAPC
            emit(5,0,target[q]);
        }
        uint64_t dev=uint64_t(device)<<32;
        emit(dev|8,0,valid|(b.pa+3*block)); // MAPD, two events
        for(unsigned q=0;q<2;q++){
            emit(dev|10,(uint64_t(8192+q)<<32)|q,q);
            emit(dev|12,q,0);
            emit(5,0,target[q]);
            emit(dev|3,q,0); // INT must reach the selected CPU
            emit(5,0,target[q]);
        }
        b.clean();
        stage=4;
        for(unsigned i=0;i<2;i++)if(tables[i]){
            uint64_t addr=b.pa+i*block;
            // Linux its_probe_baser_psz probes the page size with Valid
            // clear. Always cover the same 64 KiB allocation.
            detail=1+i;
            remember(b,0,tables[i]);
            unsigned code=2;
            for(;;){
                b.put(0,tables[i],uint64_t(code)<<8);
                uint64_t probe=b.get(0,tables[i]);
                if(probe&valid)return false;
                if(((probe>>8)&3)==code)break;
                if(!code)return false;
                --code;
            }
            uint64_t layout=addr|(code<<8)|((16u>>(2*code))-1);
            detail=3+i;
            if(!base(b,0,tables[i],valid|layout))return false;
        }
        detail=5;
        uint64_t queue=b.pa+2*block;
        remember(b,0,0x80);
        if(!base(b,0,0x80,valid|queue|15))return false;
        detail=6;
        if(b.get(0,0x90))return false;
        b.put(0,0x88,0);
        stage=5;
        // Validate both sets of bases before enabling either CPU.
        for(unsigned q=0;q<2;q++){
            unsigned r=q+1;
            uint64_t prop=b.pa+4*block,pend=b.pa+(5+q)*block;
            detail=1+3*q;
            if(b.get32(r,0)&9)return false;
            remember(b,r,0x70);
            if(!base(b,r,0x70,prop|idbits))return false;
            detail=2+3*q;
            remember(b,r,0x78);
            if(!base(b,r,0x78,pend))return false;
        }
        for(unsigned q=0;q<2;q++){
            unsigned r=q+1;
            detail=3+3*q;
            if(!enableLpis(b,r))return false;
        }
        stage=6;detail=1;
        b.put32(0,0,ctl|1);
        if(!(b.get32(0,0)&1))return false;
        b.put(0,0x88,n*8);
        for(unsigned i=0;i<2000;i++){
            uint64_t read=b.get(0,0x90);
            if(read&1){detail=2;return false;}
            detail=read==n*8?4:3;
            if(read==n*8 && b.delivered()){stage=7;detail=0;return true;}
            b.pause();
        }
        return false;
    }
};
}
