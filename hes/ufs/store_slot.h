#pragma once
#include "store_transport.h"
namespace hesstore {
// Caller holds the same diskLock as hesReadPages and pins the retained 64 KiB
// mapping. Use the HES slot layout and command type, not Iceland's DMA base.
template<bool external=false,class IO> bool executeSlot(IO &io,volatile uint32_t *w,uint32_t base,
    uint64_t task,const Command &c,uint32_t bytes,uint8_t *dst,const uint8_t *src,Completion &result){
    result=Completion{};
    if(!w || (uintptr_t(w)&4095) || (base&65535) || base<0xbd220000 ||
       base>=0xc0000000 || task<0xc0001000ULL || task>0xfffff000ULL || (task&4095))return false;
    // Rebuild and compare the entire UPIU at the last boundary before DMA.
    Command expected{};
    if(c.bytes[16]==0x35){
        if(external || bytes || src || dst)return false;
        expected.bytes[0]=1;expected.bytes[16]=0x35;
    }else{
        uint64_t lba=0;
        for(unsigned i=18;i<=21;i++)lba=lba*256+c.bytes[i];
#ifdef HES_EXTERNAL_SEED
        if constexpr(external){
            if(!dst || src || !hesext::extent(lba,c.bytes[24]))return false;
        }else if(c.bytes[24]>8)return false;
#else
        static_assert(!external,"external seed support disabled");
#endif
        if(bool(src)==bool(dst) || bytes!=4096u*c.bytes[24] ||
           !expected.build(lba,c.bytes[24],src!=nullptr,c.bytes[17]==8))return false;
    }
    for(unsigned i=0;i<32;i++)if(expected.bytes[i]!=c.bytes[i])return false;
    // The external read follows the mounted root read's ownership checks.
    // Full inventory after cache maintenance, once before submission and
    // once before acknowledging completion. Recheck UFS, USB, mappings,
    // IRQ and HCI at every poll. Ordinary store I/O keeps all full scans.
    auto owned=[&](bool full){
        if constexpr(external){if(!full)return io.heldCurrent();}
        return io.held();
    };
    auto valid=[&](bool full=true){
        return owned(full) && io.read(0x50)==base && !io.read(0x54) && io.read(0x60)==1 &&
            io.read(0x70)==task && !io.read(0x74) && !io.read(0x78) && !io.read(0x80) &&
            !io.read(0x24) && io.read(0x34)==1 && io.read(0x30)==0x10f &&
            !io.read(0x300) && !io.read(0x18);
    };
    auto idle=[&](bool full=true){return valid(full) && !io.read(0x58) && !io.read(0x64) && io.read(0x20)==0x400;};
    if(!idle(false))return false;
    io.syncBytes=4096+bytes;
    for(unsigned i=0;i<io.syncBytes/4;i++)w[i]=0;
    auto q=reinterpret_cast<volatile uint8_t *>(w+256);
    auto data=reinterpret_cast<volatile uint8_t *>(w+1024);
    uint32_t header=src?0x03000000u:dst?0x05000000u:0x01000000u;
    w[0]=header;w[2]=15;w[4]=base+1024;w[6]=0x80010;
    w[7]=bytes?0x180001:0x180000;
    if(bytes){w[280]=base+4096;w[283]=bytes-1;}
    for(unsigned i=0;i<32;i++)q[i]=expected.bytes[i];
    if(src)for(unsigned i=0;i<bytes;i++)data[i]=src[i];
    io.sync();
    if(!idle() || w[0]!=header || w[1] || w[2]!=15 || w[3] || w[4]!=base+1024 || w[5] ||
       w[6]!=0x80010 || w[7]!=(bytes?0x180001u:0x180000u) ||
       (bytes && (w[280]!=base+4096 || w[281] || w[282] || w[283]!=bytes-1)))return false;
    for(unsigned i=0;i<32;i++)if(q[i]!=expected.bytes[i])return false;
    io.write(0x58,1);
    for(unsigned i=0;i<512;i++){
        unsigned door=io.read(0x58), note=io.read(0x64), status=io.read(0x20);
        if(!valid(false) || (door&~1u) || (note&~1u) || (status&~0x401u))return false;
        if(!door && note==1 && status==0x401){
            io.sync();
            result.ocs=uint8_t(w[2]);
            for(unsigned j=0;j<32;j++)result.response[j]=q[32+j];
            if(!result.good() || !valid() || io.read(0x58) || io.read(0x64)!=1 ||
               io.read(0x20)!=0x401)return false;
            io.write(0x64,1);io.write(0x20,1);
            if(!idle(false))return false;
            // The slot is copyback RAM, not the controller's MMIO. All DMA
            // has completed, caches are synchronized, and the caller holds
            // the same lock until the copy has finished.
            if(dst)__builtin_memcpy(dst,const_cast<const uint8_t *>(data),bytes);
            return true;
        }
        if(i<24)io.shortWait();else io.wait();
    }
    return false;
}
}
