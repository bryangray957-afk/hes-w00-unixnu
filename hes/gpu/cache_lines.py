"""Generate the HES A840 page probe and R159 cache maintenance paths."""
from pathlib import Path


def render(src, *, vm16k=False):
    if vm16k:
        query = 'IOReturn NativeAdrenoQueryCpuPages('
        match = 'NativeAdrenoCpuGeometryMatches(*out,PAGE_SIZE)'
        if src.count(query) != 1 or src.count(match) != 1:
            raise ValueError('A840 CPU page probe changed')
        geometry = Path(__file__).with_name('HesVmPageGeometry.h').read_text()
        src = src.replace(query,geometry+'\n'+query).replace(match,'hesVm16kGeometry(*out,PAGE_SIZE)')
    # NativeAdrenoCpu validates page alignment, maps individual DRAM pages,
    # and pins each barrier-delimited batch to one core. Keep that boundary
    # and the precise operation for each direction of DMA.
    anchor = 'static IOReturn maintainOwnedPages('
    if src.count(anchor) != 1:
        raise ValueError('A840 cache maintenance entry changed')
    src = src.replace(anchor, r'''namespace {
template<NativeAdrenoCacheOperation Op>
static inline void hesMaintainLine(uintptr_t va)
{
    if constexpr(Op==NativeAdrenoClean)__asm__ volatile("dc cvac, %0"::"r"(va):"memory");
    else if constexpr(Op==NativeAdrenoCleanInvalidate)__asm__ volatile("dc civac, %0"::"r"(va):"memory");
    else __asm__ volatile("dc ivac, %0"::"r"(va):"memory");
}
template<NativeAdrenoCacheOperation Op>
static inline void hesMaintainRange(uintptr_t va,uintptr_t end,size_t line)
{
    if(line==64 && !((end-va)&511u)){
        for(;va<end;va+=512){
#pragma clang loop unroll(full)
            for(unsigned i=0;i<8;++i)hesMaintainLine<Op>(va+i*64u);
        }
    }else{
        for(;va<end;va+=line)hesMaintainLine<Op>(va);
    }
}
static inline void hesMaintainRange(uintptr_t va,uintptr_t end,size_t line,NativeAdrenoCacheOperation op)
{
    if(op==NativeAdrenoClean)hesMaintainRange<NativeAdrenoClean>(va,end,line);
    else if(op==NativeAdrenoCleanInvalidate)hesMaintainRange<NativeAdrenoCleanInvalidate>(va,end,line);
    else hesMaintainRange<NativeAdrenoInvalidate>(va,end,line);
}
}
''' + anchor)
    loops = (
        ('for(;address<stop;address+=line)', 'hesMaintainRange(address,stop,line,op);\n        address=stop;'),
        ('for(uintptr_t address=alias,end=alias+4096;address<end;address+=line)',
         'hesMaintainRange(alias,alias+4096,line,op);'),
        ('for(uintptr_t address=ranges[i].address;address<end;address+=line)',
         'hesMaintainRange<Op>(ranges[i].address,end,line);'),
    )
    for head, replacement in loops:
        if src.count(head) != 1:
            raise ValueError('A840 cache loop changed')
        start = src.index(head)
        end = src.index('}', start) + 1
        body = src[start:end]
        if body.count(';') != 5 or any(body.count('dc '+op+',') != 1 for op in ('cvac','civac','ivac')):
            raise ValueError('A840 cache operation changed')
        src = src[:start] + replacement + src[end:]
    return src
