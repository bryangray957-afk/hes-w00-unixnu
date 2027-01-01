"""Check the HES CPU-side command observer with a mock wired descriptor."""
from pathlib import Path
import subprocess, tempfile
code=(Path(__file__).resolve().parents[1]/'gpu/ib_descriptor.inc').read_text()
harness=r'''
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstddef>
enum {kIOReturnSuccess=0,kIOReturnUnsupported=1,kIOReturnBadArgument=2,kIOReturnIOError=3};
struct Descriptor {
    size_t length=4096, calls=0; bool partial=false;
    uint32_t words[1024];
    size_t getLength(){return length;}
    size_t readBytes(size_t off,void *out,size_t n){
        ++calls; assert(off+n<=length && length<=sizeof words);
        memcpy(out,(char*)words+off,n);
        return n-partial;
    }
};
struct Memory {
    Descriptor *d; bool sys=true,imp=false,q=false;
    Descriptor *descriptor(){return d;}
    bool system(){return sys;} bool imported(){return imp;} bool quarantined(){return q;}
};
struct Mapping {Memory *memory;unsigned jobs=1;};
static int run(Mapping *m,size_t offset,size_t bytes,uint32_t *out,size_t count) {
    bool native_adreno_cached_read32=false,native_adreno_dram_read32=false;
''' +code+r'''
    return 999;
}
int main(){
    Descriptor d;Memory mem{&d};Mapping m{&mem};
    uint32_t out[1024]={};
    for(unsigned i=0;i<1024;i++)d.words[i]=0xcafe0000+i;
    assert(!run(&m,804,4096,out,823));
    for(unsigned i=0;i<823;i++)assert(out[i]==d.words[i+201]);
    assert(run(&m,808,4096,out,823)==2);
    d.length=4092;assert(run(&m,804,4096,out,823)==2);d.length=4096;
    assert(run(&m,804,4092,out,823)==2);
    assert(run(&m,0,8192,out,1025)==2);
    assert(run(&m,0,4096,out,0)==2);
    for(bool *v:{&mem.q,&mem.imp}){*v=true;assert(run(&m,0,4096,out,823)==1);*v=false;}
    mem.sys=false;assert(run(&m,0,4096,out,823)==1);mem.sys=true;
    m.jobs=0;assert(run(&m,0,4096,out,823)==1);m.jobs=1;
    mem.d=nullptr;assert(run(&m,0,4096,out,823)==1);mem.d=&d;
    assert(d.calls==1);
    d.partial=true;assert(run(&m,804,4096,out,823)==3 && d.calls==2);
    for(unsigned i=0;i<823;i++)assert(!out[i]);
}
'''
with tempfile.TemporaryDirectory() as td:
    exe=Path(td)/'test'
    subprocess.run(['clang++','-std=c++17','-include','initializer_list','-fsanitize=address,undefined','-x','c++','-','-o',exe],input=harness,text=True,check=True)
    subprocess.run([exe],check=True)
print('IB descriptor: matching 823 words, exact end, length checks, excluded buffers, short reads OK')
