// Exercise the actual loader policy with synthetic final UEFI maps.
// No device memory, MMIO or firmware variables are accessed by this test.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <vector>
using UINT8=uint8_t;
using UINT32=uint32_t;
using UINT64=uint64_t;
using UINTN=size_t;
using BOOLEAN=int;
#define STATIC static
#define CONST const
#define VOID void
#define TRUE 1
#define FALSE 0
#define MAX_UINT64 UINT64_MAX
#define EFI_PAGE_SIZE 4096
enum { EfiReservedMemoryType,EfiLoaderCode,EfiLoaderData,EfiBootServicesCode,EfiBootServicesData,
       EfiRuntimeServicesCode,EfiRuntimeServicesData,EfiConventionalMemory };
struct EFI_MEMORY_DESCRIPTOR{
    UINT32 Type;
    UINT64 PhysicalStart,VirtualStart,NumberOfPages,Attribute;
};
static UINT64 ReadUnaligned64(const UINT64 *p){UINT64 v;memcpy(&v,p,8);return v;}
static void WriteUnaligned64(UINT64 *p,UINT64 v){memcpy(p,&v,8);}
#include "MemoryWindow.h"
#include "WindowSize.h"
using Map=std::vector<EFI_MEMORY_DESCRIPTOR>;
using Gap=std::pair<UINT64,UINT64>;
constexpr UINT64 MiB=1ull<<20,Page=4096,Block=32*MiB,Floor=0x8c0000000,Limit=0xbe5800000;
constexpr UINT64 Offset=0x1004000,Span=12870*MiB,Base=Floor+Offset,End=Base+Span;
constexpr UINT64 Reserve=DARWIN_WINDOW_RESERVE(Span),Head=512*MiB+Reserve;
static void add(Map& m,UINT64 lo,UINT64 hi,unsigned kind=EfiConventionalMemory){
    assert(!(lo%Page) && !(hi%Page) && lo<hi);
    m.push_back({kind,lo,0,(hi-lo)/Page,0});
}
static UINT64 choose(const Map& m,UINT64& usable,UINT64 head=Head){
    return DarwinWindowStart(m.data(),m.size()*sizeof(m[0]),sizeof(m[0]),Block,Offset,head,Span,
                             Floor,MAX_UINT64,0,&usable);
}
static void verify(const Map& m,UINT64 base,const std::vector<Gap>& gaps){
    UINT64 usable,excluded;
    assert(choose(m,usable)==base);
    UINT8 table[64*16+1];
    memset(table,0xff,sizeof table);
    const UINTN count=DarwinWindowExclusions(m.data(),m.size()*sizeof(m[0]),sizeof(m[0]),
                                            base,Span,table,64,&excluded);
    assert(table[64*16]==0xff && count==std::min(size_t(64),gaps.size()));
    UINT64 prior=base,total=0,expected=0;
    for(UINTN i=0;i<64;i++){
        const auto start=DarwinRangeBase(table,i),len=DarwinRangeSize(table,i);
        if(i<count){
            assert(len && start>=prior && start>=base+Head && start+len<=base+Span);
            prior=start+len;
            total+=len;
        }else assert(!start && !len);
    }
    assert(total==excluded);
    for(auto [lo,hi]:gaps){
        expected+=hi-lo;
        bool covered=false;
        for(UINTN i=0;i<count;i++){
            const auto a=DarwinRangeBase(table,i);
            if(a<=lo && a+DarwinRangeSize(table,i)>=hi)covered=true;
        }
        assert(covered);
    }
    assert(Span-expected==usable && excluded>=expected);
    if(gaps.size()<=64)assert(excluded==expected);
}
int main(){
    assert(DarwinWindowSizeValid(Span) && !DarwinWindowSizeValid(Span+Page));
    assert(End<=Limit && End+2*MiB>Limit);
    Map m;
    add(m,0x80000000,0xd0000000);
    UINT64 usable;
    assert(!choose(m,usable) && !usable);
    add(m,Floor,Limit);
    verify(m,Base,{});
    assert(!choose(m,usable,Span+Page) && !choose(m,usable,0));
    m.clear();
    // A head occupied by firmware must move the allocation. The trailing
    // overhang is then excluded even in the absence of a UEFI descriptor.
    add(m,Floor,Floor+Block,EfiBootServicesData);
    add(m,Floor+Block,Limit);
    verify(m,Base+Block,{{Limit,End+Block}});
    m.clear();
    add(m,Floor,Limit,EfiRuntimeServicesCode);
    assert(!choose(m,usable));
    m.clear();
    add(m,Floor,Floor+256*MiB);
    add(m,Floor+256*MiB,Limit,EfiBootServicesCode);
    assert(!choose(m,usable));
    for(unsigned n:{1u,16u,64u,65u,127u}){
        m.clear();
        std::vector<Gap> gaps;
        UINT64 cursor=Floor;
        for(unsigned i=0;i<n;i++){
            auto lo=Floor+(1024+i*64)*MiB,hi=lo+(1+i%23)*Page;
            add(m,cursor,lo);
            // Also exercise maps where the firmware does not describe a gap.
            unsigned types[]={EfiReservedMemoryType,EfiBootServicesCode,EfiBootServicesData,
                              EfiRuntimeServicesData,EfiRuntimeServicesCode};
            if(i%6!=5)add(m,lo,hi,types[i%6]);
            gaps.emplace_back(lo,hi);
            cursor=hi;
        }
        add(m,cursor,Limit);
        verify(m,Base,gaps);
        std::reverse(m.begin(),m.end());
        verify(m,Base,gaps);
    }
    puts("DarwinBoot: nominal and shifted 12870 MiB spans, unavailable head, missing bank, 1..127 holes and 64-range coalescing OK");
}
