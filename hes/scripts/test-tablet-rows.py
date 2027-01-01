"""Compare both native color curves and all 65536 binary16 encodings."""
from pathlib import Path
import runpy,subprocess,tempfile
root=Path(__file__).resolve().parents[2]
driver=root/'upstream/drivers/GopFramebuffer'
source=(driver/'NativeLegacyDisplay.cpp').read_text()
start=source.index('// One byte per positive half bit pattern')
base=source[start:source.index('#if defined(NATIVE_LEGACY_MACOS)',start)]
fast=runpy.run_path(str(root/'hes/display/tablet_rows.py'))['inject'](base)
test=r'''
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include "NativeHalfCodes.h"
static unsigned curve;
#define IOMalloc malloc
#define IOFree(p,n) free(p)
#define PE_parse_boot_argn(a,b,c) (*(b)=curve)
namespace old {
'''+base+'\n}\nnamespace updated {\n'+fast+r'''
}
int main(int argc,char **argv){
    curve=atoi(argv[1]);
    constexpr unsigned n=65536;
    auto src=new uint64_t[n];
    auto a=new uint32_t[n]; auto b=new uint32_t[n];
    for(uint64_t i=0;i<n;i++)src[i]=i|((65535-i)<<16)|(((i*119)&65535)<<32);
    assert(old::convertHalfRows(a,n*4,1024,src,n*8,2048,256,256));
    assert(updated::convertHalfRows(b,n*4,1024,src,n*8,2048,256,256));
    assert(!memcmp(a,b,n*4));
    assert(!updated::convertHalfRows(b,n*4-1,1024,src,n*8,2048,256,256));
    assert(!updated::convertHalfRows(b,n*4,1024,src,n*8-1,2048,256,256));
    delete[] src;delete[] a;delete[] b;
}
'''
with tempfile.TemporaryDirectory() as d:
    binary=Path(d)/'rows'
    subprocess.run(['xcrun','clang++','-std=c++17','-I',driver,'-O2','-fsanitize=address,undefined',
                    '-x','c++','-','-o',binary],input=test,text=True,check=True)
    for mode in ('1','2'):subprocess.run([binary,mode],check=True)
print('All FP16 values, both curves, BGRA output and bounds OK')
