#pragma once
#include <stdint.h>
#include "../system/HesUnixnuBase.h"
namespace hesufs {
// Fixed 4 MiB read arena. Pages are never mapped from the client's
// descriptor and are handed to the CPU only after a clean READ completion.
// One mask owns up to four distinct, ordered 256 KiB slots per command.
struct RootRead {
    static constexpr uint64_t bus=0x110800000ull;
    static constexpr unsigned count=16,prdPages=64,parts=4,page=4096;
    static constexpr unsigned stride=prdPages*page,maxPages=parts*prdPages;
    static constexpr unsigned all=(1u<<count)-1;
    static constexpr unsigned chunks(unsigned n){return (n+prdPages-1)/prdPages;}
    static constexpr uint64_t address(unsigned slot){return bus+uint64_t(slot)*stride;}
    // Direct reads lease one contiguous IOVA run in the existing S1
    // client aperture. The upper bit is never a fixed-buffer reservation.
    static constexpr unsigned direct=1u<<31,unit=28,slots=64;
    static constexpr uint64_t clientBase=0x11001c000ull;
    static constexpr unsigned units(unsigned n){return (n+unit-1)/unit;}
    static constexpr bool inClient(uint64_t a,unsigned n){
        return n && n<=maxPages && a>=clientBase &&
            a-clientBase<=uint64_t(unit*slots-n)*page &&
            (a-clientBase)%(page*unit)==0;
    }
    // Borrow the window's existing, request-private scratch. No allocation
    // and no large arrays on the page-in thread's kernel stack.
    struct Scratch {
        unsigned char digest[maxPages*32];
        unsigned char *va[maxPages];
        uint64_t pa[maxPages];
        uint16_t index[512];
        enum { Explicit=0, Test=1, Fast=2 };
        unsigned policy;
    };
    // Data extents of the three verified system images only. The
    // digest tables, seed, writable tail and Android never qualify.
    static constexpr bool allowed(unsigned lba,unsigned n){
        if(!n || n>maxPages || lba<heslba::os0 || lba>=heslba::app1 ||
           n>512-(lba-heslba::os0)%512)return false;
        const unsigned end=unsigned(lba<heslba::os1?heslba::os1:lba<heslba::sys1?heslba::sys1:heslba::app1);
        return n<=end-lba;
    }
    static unsigned choose(unsigned used,unsigned n){
        if(!n || n>maxPages || (used&~all))return 0;
        unsigned free=all&~used,mask=0;
        for(unsigned k=chunks(n);k;--k){
            if(!free)return 0;
            mask|=free&-free;
            free&=free-1;
        }
        return mask;
    }
    static bool valid(unsigned lba,unsigned n,unsigned mask){
        return allowed(lba,n) && !(mask&~all) && unsigned(__builtin_popcount(mask))==chunks(n);
    }
    // No WRITE, reset, discard or sync command can be emitted here.
    static __attribute__((noinline)) bool encode(unsigned lba,unsigned n,unsigned mask,
        unsigned id,unsigned *desc,unsigned *cmd,uint64_t client=0){
        if(id>=64 || (chunks(n)>2 && id>=16))return false;
        if(mask==direct){
            if(!allowed(lba,n) || !inClient(client,n))return false;
        }else if(client || !valid(lba,n,mask))return false;
        const unsigned nr=chunks(n);
        desc[0]=0x05000000;desc[7]=0x180000u+nr;
        cmd[0]=0x4001|(id<<24);cmd[3]=__builtin_bswap32(n*page);
        auto p=reinterpret_cast<unsigned char *>(cmd);
        p[16]=0x28;p[23]=n>>8;p[24]=n;
        for(unsigned j=0;j<4;j++)p[18+j]=lba>>(24-j*8);
        for(unsigned i=0;i<nr;i++){
            auto prd=cmd+24+4*i;
            uint64_t a=client?client+i*stride:address(__builtin_ctz(mask));
            unsigned pages=n<prdPages?n:prdPages;
            prd[0]=unsigned(a);prd[1]=unsigned(a>>32);prd[2]=0;prd[3]=pages*page-1;
            if(!client)mask&=mask-1;
            n-=pages;
        }
        return true;
    }
};
}
