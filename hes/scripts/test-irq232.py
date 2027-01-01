import subprocess, tempfile
from pathlib import Path
source=r'''
#include <stdint.h>
#include <cassert>
using IOReturn=int;
constexpr int kIOReturnSuccess=0;
#include "hes/usb/prepare216.h"
unsigned cfg=0xa003, calls, masks;
bool fail, fire, maskFail;
extern "C" int armcpu_spi_attach(uint32_t n,bool edge,void(*handler)(void*),void* arg,uint32_t* out,uint64_t*){
    assert(n==165 && !edge);
    ++calls;
    *out=cfg;
    if(fire)handler(arg);
    return fail;
}
extern "C" int armcpu_spi_mask(uint32_t n,bool mask){
    assert(n==165 && mask);
    ++masks;
    return maskFail;
}
int main(){
    using hes216::prepare;
    uint32_t r[457]={};
    assert(prepare(nullptr)==32 && prepare(r)==32);
    r[72]=0x33313130; r[80]=0x4020400a;
    assert(prepare(r)==32 && !calls);
    r[451]=1u<<22;
    fail=true; assert(prepare(r)==33 && !masks);
    fail=false; assert(prepare(r)==47 && masks==1);
    maskFail=true; assert(prepare(r)==43);
    maskFail=false; cfg=0xa007; assert(prepare(r)==39);
    cfg=0xa003; fire=true; assert(prepare(r)==63 && masks==5);
}
'''
with tempfile.TemporaryDirectory() as d:
    exe=Path(d)/'irq'
    subprocess.run(['xcrun','clang++','-std=c++17','-x','c++','-I.', '-', '-o',exe],input=source,text=True,check=True,cwd=Path(__file__).resolve().parents[2])
    subprocess.run([exe],check=True)
print('D232 IRQ checks passed')
