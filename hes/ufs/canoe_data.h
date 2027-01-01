#pragma once
#include "../system/data_layout.h"

// BaldurUfs/RootCommands.h transfer limits and SCSI semantics. HES uses
// separate MCQ submission and completion queues and its own private S1 bank.
namespace hesstore {
struct DataCommand {
    static constexpr unsigned prdPages=64, runs=4, maxPages=prdPages*runs;
    static constexpr unsigned stages=16, scratch=stages, count=stages+1;
    static constexpr unsigned page=4096, stride=prdPages*page;
    // The first four S1 leaves hold rings, root leases and ITS. Data has
    // three further leaves. The unused tail of the third stays unmapped.
    static constexpr uint64_t bus=0x110800000ull;
    static constexpr unsigned primary=1, backup=124637183, mirror=124636672;
    enum Phase : unsigned { Closed, Inspect, Publish, Mounted, Failed };
    enum Kind : uint8_t { Read, Cached, Fua, Sync, Header, Gpt };
    Kind kind=Read;
    unsigned lba=0, length=0, nr=0;
    struct Span { unsigned index,pages; } run[runs]{};
    bool inbound()const{return kind==Read || kind==Gpt;}
    bool write()const{return kind==Cached || kind==Fua || kind==Header;}
    static constexpr bool inside(uint64_t b,unsigned n){return n && b<blocks && n<=blocks-b;}
    static constexpr uint64_t address(unsigned index){return bus+uint64_t(index)*stride;}
    bool append(unsigned index,unsigned n){
        if(!n || n>prdPages || index>=count || nr>=runs)return false;
        for(unsigned i=0;i<nr;i++)if(index==run[i].index)return false;
        run[nr++]={index,n};
        length+=n;
        return true;
    }
    bool valid(unsigned phase)const{
        if(phase!=Inspect && phase!=Publish && phase!=Mounted)return false;
        if(kind==Sync)return !lba && !length && !nr && phase!=Inspect;
        if(!length || length>maxPages || !nr || nr>runs)return false;
        unsigned sum=0,seen=0;
        for(unsigned i=0;i<nr;++i){
            auto v=run[i];
            if(v.index>=count || !v.pages || v.pages>prdPages || (seen&(1u<<v.index)))return false;
            seen|=1u<<v.index;
            sum+=v.pages;
        }
        if(sum!=length)return false;
        const bool small=nr==1 && run[0].index==scratch;
        if(kind==Gpt)return phase==Inspect && small &&
            ((length==1 && (lba==primary || lba==backup)) ||
             (length==4 && (lba==2 || lba==mirror)));
        if(lba<first || !inside(uint64_t(lba)-first,length))return false;
        if(kind==Read)return true;
        // Only the provisioning transaction owns block 0, exactly once.
        if(kind==Header)return phase==Publish && lba==first && length==1 && small;
        if(phase!=Mounted || (kind!=Fua && kind!=Cached) || lba==first)return false;
        if(lba<first+blocks-pages)return length==1 && small;
        return !(seen&(1u<<scratch)) || small;
    }
    // Both UPIU lengths are big endian. 256 pages needs byte 23 as well
    // as byte 24. SYNC has no data direction, transfer length or PRDs.
    __attribute__((noinline)) bool encode(unsigned phase,unsigned id,unsigned *desc,unsigned *cmd)const{
        if(id>=64 || !valid(phase))return false;
        desc[0]=inbound()?0x05000000u:write()?0x03000000u:0x01000000u;
        desc[7]=0x180000u+nr;
        cmd[0]=1u|(id<<24)|(inbound()?0x4000u:write()?0x2000u:0);
        cmd[3]=__builtin_bswap32(length*page);
        auto p=reinterpret_cast<uint8_t *>(cmd);
        p[16]=inbound()?0x28:write()?0x2a:0x35;
        p[17]=kind==Fua || kind==Header?8:0;
        for(unsigned i=0;i<4;i++)p[18+i]=uint8_t(lba>>(24-i*8));
        p[23]=uint8_t(length>>8);p[24]=uint8_t(length);
        for(unsigned i=0;i<nr;++i){
            auto prd=cmd+24+i*4;
            uint64_t a=address(run[i].index);
            prd[0]=unsigned(a);prd[1]=unsigned(a>>32);
            prd[2]=0;prd[3]=run[i].pages*page-1;
        }
        return true;
    }
};
static_assert(first+blocks==end-reserve && end<0x100000000ull);
static_assert(DataCommand::address(DataCommand::count)<=DataCommand::bus+3*2097152);
}
