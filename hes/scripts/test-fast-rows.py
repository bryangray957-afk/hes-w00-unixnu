"""Test the private native-frame converter against the previous tablet implementation."""
from pathlib import Path
import argparse
import runpy
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
driver = root/'upstream/drivers/GopFramebuffer'
display = root/'hes/display'
args = argparse.ArgumentParser(description=__doc__)
args.add_argument('generated', type=Path, help='generated NativeLegacyDisplay.cpp')
args.add_argument('--benchmark', action='store_true')
options = args.parse_args()
source = (driver/'NativeLegacyDisplay.cpp').read_text()
s = source.index('// One byte per positive half bit pattern')
reference = runpy.run_path(str(display/'tablet_rows.py'))['inject'](
    source[s:source.index('#if defined(NATIVE_LEGACY_MACOS)', s)])
generated = options.generated.read_text()
if 'hesPackedRow(' not in generated:
    generated = runpy.run_path(str(display/'fast_present.py'))['grouped_rows'](generated)
s = generated.index('// One byte per half bit pattern')
table = generated[s:generated.index('// Rows of RGBA half floats', s)]
s = generated.index('static inline uint32_t hesPackedColor(')
actual = table + generated[s:generated.index('\n}', generated.index('static bool convertHalfRows(', s))+2]
assert 'hesPackedRow(in,' in actual and 'if(grouped)' in actual
code = r'''
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <time.h>
#include "NativeHalfCodes.h"
static unsigned curve;
#define IOMalloc malloc
#define IOFree(p,n) free(p)
#define PE_parse_boot_argn(a,b,c) (*(b)=curve)
static uint64_t mach_absolute_time(){return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);}
static void absolutetime_to_nanoseconds(uint64_t a,uint64_t *n){*n=a;}
static void hes_record(const char *){}
namespace old {
''' + reference + r'''
}
namespace updated {
''' + actual + r'''
}
constexpr unsigned N=1440*2304;
static int order(const void *a,const void *b){
    auto l=*static_cast<const uint64_t *>(a),r=*static_cast<const uint64_t *>(b);
    return l<r?-1:l>r;
}
__attribute__((noinline)) static bool convert(bool fast,uint64_t *src,uint32_t *dst){
    if(fast)return updated::convertHalfRows(dst,4*N,5760,src,8*N,11520,1440,2304,0,true);
    return old::convertHalfRows(dst,4*N,5760,src,8*N,11520,1440,2304);
}
int main(int argc,char **argv){
    curve=atoi(argv[1]);
    auto src=new uint64_t[N];
    auto a=new uint32_t[N],b=new uint32_t[N+1];
    unsigned random=777;
    for(unsigned scene=0;scene<5;scene++){
        for(unsigned i=0;i<N;i++){
            random=random*1664525u+1013904223u;
            uint64_t v=0x3c00380038803080ULL;
            if(scene==0){
                // Every FP16 code in all three channels, in mixed and uniform groups.
                const uint64_t h=(i<65536?i:i/8)&65535;
                v=h|((65535-h)<<16)|(((h*119)&65535)<<32)|(h<<48);
            }
            if(scene==2)v+=i&1023;
            if(scene==3 || (scene==4 && ((i/71)%4==0 || (i/1440)%23==2)))
                v+=uint64_t(random)*0x42000143 & 0x03ff03ff03ffULL;
            src[i]=v;
        }
        b[N]=0xabad1dea;
        assert(convert(false,src,a) && convert(true,src,b));
        assert(!memcmp(a,b,N*4) && b[N]==0xabad1dea);
        if(argc>2 && scene){
            constexpr int count=25;
            uint64_t t[2][count];
            for(int j=0;j<count;j++)for(int k=0;k<2;k++){
                int p=(j+k)%2;
                uint64_t start=mach_absolute_time();
                assert(convert(p,src,p?b:a));
                t[p][j]=mach_absolute_time()-start;
            }
            assert(!memcmp(a,b,N*4));
            for(auto &set:t)qsort(set,count,sizeof(uint64_t),order);
            const char *names[]={"all","solid","gradient","texture","mixed"};
            printf("curve %u %-8s baseline %llu us grouped %llu us (median %u, host)\n",
                   curve,names[scene],t[0][count/2]/1000,t[1][count/2]/1000,count);
        }
    }
    for(bool cached:{false,true}){
        for(unsigned skew:{0u,1u}){
            // A 32-bit aligned slot and GOP destinations must retain scalar stores.
            memset(b,0,(N+1)*4);
            assert(updated::convertHalfRows(b+skew,4*N,5760,src,8*N,11520,1440,2304,7,cached));
            assert(!memcmp(a,b+skew,N*4) && !b[skew?0:N]);
            assert(!updated::convertHalfRows(b,4*N-1,5760,src,8*N,11520,1440,2304,0,cached));
            assert(!updated::convertHalfRows(b,4*N,5760,src,8*N-1,11520,1440,2304,0,cached));
            assert(!updated::convertHalfRows(b,4*N,5756,src,8*N,11520,1440,2304,0,cached));
            assert(!updated::convertHalfRows(b,4*N,5760,src,8*N,11512,1440,2304,0,cached));
        }
    }
    memset(b,0,(N+1)*4);
    assert(updated::convertHalfRows(b,4*N,5760,src,8*N,11520,1439,2304,0,true));
    for(unsigned y=0;y<2304;y++)assert(!memcmp(a+y*1440,b+y*1440,1439*4) && !b[y*1440+1439]);
    delete[] src;delete[] a;delete[] b;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/'rows'
    for bench in ([False,True] if options.benchmark else [False]):
        flags = (['-mgeneral-regs-only','-fno-vectorize','-fno-slp-vectorize'] if bench else
                 ['-fsanitize=address,undefined','-fno-sanitize-recover=all'])
        subprocess.run(['xcrun','clang++','-std=c++17','-include','initializer_list','-I',driver,'-O2',
                        *flags,'-x','c++','-','-o',exe],input=code,text=True,check=True)
        for mode in ('1','2'):
            subprocess.run([exe,mode]+(['benchmark'] if bench else []),check=True)
print('Both curves, all binary16 patterns, cached/GOP/odd-width rows, offsets and bounds OK')
