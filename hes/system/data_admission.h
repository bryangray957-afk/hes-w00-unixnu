#pragma once
#include <stdint.h>
#include <string.h>
#include "data_layout.h"
#include "../ufs/canoe_data.h"
#include "../../upstream/drivers/RamBlock/PersistOverlay.h"

namespace hesstore {
// The usual 30 pinned sectors have already been read on LUN 0. Validate
// the live GPT through MCQ too, including the exact authorization boundary.
// This routine never takes an LBA, partition name or size from a boot arg.
struct DataAdmission {
    using C=DataCommand;
    static constexpr unsigned B=4096;
    enum Result : unsigned { Fresh, Resume, Disabled, Layout, Other, NotZero,
                             ReadError, Unavailable, SealError, ConfirmError };
    static constexpr uint8_t uuid[16]={0xb1,0xca,0x30,0x9c,0x5f,0x65,0x25,0x4d,
                                      0x83,0x14,0x3a,0x7a,0x19,0x0c,0xdd,0x87};
    static bool nonzero(const uint8_t *p,unsigned n){
        unsigned i=0;
        if(!(uintptr_t(p)&7)){
            uint64_t any=0;
            for(;n-i>=8;i+=8){
                uint64_t v;
                __builtin_memcpy(&v,p+i,8);
                any|=v;
            }
            if(any)return true;
        }
        for(;i<n;++i)if(p[i])return true;
        return false;
    }
    static bool named(const uint8_t *e,const char *name){
        for(unsigned i=0;i<36;i++){
            if(e[57+i*2] || e[56+i*2]!=uint8_t(*name))return false;
            if(*name)++name;
        }
        return !*name;
    }
    static bool gpt(uint8_t *a,uint8_t *b,const uint8_t *ta,const uint8_t *tb){
        using persist::get32;
        using persist::get64;
        auto valid=[](uint8_t *h,const uint8_t *t,bool backup){
            if(memcmp(h,"EFI PART",8) || get32(h+8)!=65536 || get32(h+12)!=92 ||
               get32(h+20) || get64(h+24)!=(backup?C::backup:1) ||
               get64(h+32)!=(backup?1:C::backup) || get64(h+40)!=6 ||
               get64(h+48)!=C::mirror-1 || get64(h+72)!=(backup?C::mirror:2) ||
               get32(h+80)!=128 || get32(h+84)!=128 ||
               get32(h+88)!=persist::crc32(t,4*B))return false;
            auto crc=get32(h+16);
            persist::put32(h+16,0);
            auto computed=persist::crc32(h,92);
            persist::put32(h+16,crc);
            return crc==computed;
        };
        if(!valid(a,ta,false) || !valid(b,tb,true) || !nonzero(a+56,16) ||
           memcmp(a+56,b+56,16) || memcmp(ta,tb,4*B))return false;
        auto unixnu=ta+64*128, android=ta+62*128, efi=ta+63*128;
        if(!named(unixnu,"unixnu") || !named(android,"userdata") || !named(efi,"efisp") ||
           memcmp(unixnu+16,uuid,16) || get64(unixnu+32)!=begin || get64(unixnu+40)!=end-1 ||
           get64(android+32)!=4573184 || get64(android+40)!=begin-1 ||
           get64(efi+32)!=end || get64(efi+40)!=C::mirror-1)return false;
        for(unsigned i=0;i<128;i++){
            const auto e=ta+i*128;
            if(!nonzero(e,128))continue;
            auto lo=get64(e+32),hi=get64(e+40);
            if(!nonzero(e,16) || !nonzero(e+16,16) || lo<6 || hi<lo || hi>=C::mirror)return false;
            for(unsigned j=0;j<i;j++){
                const auto p=ta+j*128;
                if(!nonzero(p,16))continue;
                if(!memcmp(p+16,e+16,16) || (hi>=get64(p+32) && lo<=get64(p+40)))return false;
            }
        }
        return true;
    }
    // The standard SHNGDATA header stays readable by the upstream tools.
    // Require the entire block, including HES ownership and geometry, to
    // match byte-for-byte. Never adopt, reset or repair a foreign overlay.
    static void seal(uint8_t *p,const uint8_t *seed){
        persist::encodeHeader(p,pages,seed,1);
        memcpy(p+64,"HESDATA1",8);
        memcpy(p+72,uuid,16);
        persist::put64(p+88,first);
        persist::put64(p+96,blocks);
        persist::put32(p+104,persist::crc32(p,104));
    }
    template<class IO> static bool partition(IO &io){
        // One of the preallocated stages is private until attachStore.
        auto p=io.buffer(0);
        return io.pinned() && io.gpt(1,1,p) && io.gpt(C::backup,1,p+B) &&
               io.gpt(2,4,p+2*B) && io.gpt(C::mirror,4,p+6*B) &&
               gpt(p,p+B,p+2*B,p+6*B);
    }
    // No two in-flight commands share a stage. A batch must be completely
    // reaped, even if the first block is not empty or a peer has failed.
    template<class IO> static Result scan(IO &io,uint64_t limit=blocks){
        if(!limit || limit>blocks)return ReadError;
        uint64_t checked=0;
        while(checked<limit){
            unsigned n=unsigned(limit-checked);
            if(n>C::stages*C::prdPages)n=C::stages*C::prdPages;
            if(!io.scan(checked,n))return ReadError;
            for(unsigned i=0,remaining=n;remaining;++i){
                unsigned len=remaining>C::prdPages?C::prdPages:remaining;
                if(nonzero(io.buffer(i),len*B))return NotZero;
                remaining-=len;
            }
            checked+=n;
            io.progress(checked);
        }
        return Fresh;
    }
    // A blank bitmap is already the on-disk representation of an empty
    // overlay. Write only the header, FUA, sync, and read it back. A crash
    // at any point leaves either zeros, a recognizable store, or a refusal.
    template<class IO>
    static Result admit(IO &io,const uint8_t *seed,unsigned probe,bool allowed){
        if(!allowed || !seed || !nonzero(seed,32))return Disabled;
        if(probe!=0 && probe!=5)return Other;
        if(!io.start())return Unavailable;
        if(!partition(io))return Layout;
        auto block=io.buffer(0),want=block+B;
        seal(want,seed);
        if(!io.header(block))return ReadError;
        if(!probe)return memcmp(block,want,B)?Other:Resume;
        if(nonzero(block,B))return Other;
        auto result=scan(io);
        if(result!=Fresh)return result;
        if(!partition(io))return Layout;
        if(!io.header(block) || nonzero(block,B))return ConfirmError;
        seal(want,seed);
        if(!io.publish(want) || !io.flush())return SealError;
        if(!io.header(block) || memcmp(block,want,B))return ConfirmError;
        return Fresh;
    }
};
}
