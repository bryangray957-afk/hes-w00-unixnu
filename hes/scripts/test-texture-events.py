"""Exercise the exact plugin marker and KMD receiver with a mock service."""
import os
from pathlib import Path
import subprocess
import tempfile

from hes_texture_events import CLIENTS, SITES, decode

gpu=Path(__file__).resolve().parents[1]/'gpu'
code=r'''
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <string>
static const char *caller="WindowServer";
static bool isRenderServer(const char *name,size_t sz){return !strncmp(name,"WindowServer",sz);}
static void proc_selfname(char *p,int n){snprintf(p,n,"%s",caller);}
static constexpr int kIOReturnUnsupported=-1;
static unsigned reports;
static void hes_record(const char *msg){++reports;puts(msg);}
static int receive(unsigned value){
'''+(gpu/'texture_observer.inc').read_text()+r'''
    return 0;
}
enum Format { MTLPixelFormatInvalid=0,MTLPixelFormatBGRA8Unorm=80,MTLPixelFormatBGRA8Unorm_sRGB=81,
              MTLPixelFormatRGBA16Float=115,MTLPixelFormatRGBA8Unorm=70,MTLPixelFormatRGBA8Unorm_sRGB=71,
              MTLPixelFormatBGR10A2Unorm=94 };
constexpr unsigned MTLTextureUsageRenderTarget=4;
struct MTLTextureDescriptor {unsigned width,height,usage,storageMode;Format pixelFormat;};
struct NMV2DeviceState {unsigned _acceleratorPort;};
unsigned sent;
static void nm_hes_stage(unsigned port,unsigned code){
    ++sent;assert(port==7);assert(receive(code)==kIOReturnUnsupported);
}
'''+(gpu/'texture_marker.inc').read_text()
# Use C++ field access in the host fixture instead of Objective-C property syntax.
code=code.replace('desc.', 'desc->')+r'''
int main(){
    NMV2DeviceState state{7};
    MTLTextureDescriptor d{320,240,4,0,MTLPixelFormatBGRA8Unorm};
    assert(receive(1)==0 && receive(0x200)==0 && receive(0x5300)==0 && receive(0x7100)==0);
    caller="unrelated";
    assert(receive(0x5139)==-1 && reports==0);
    caller="WindowServer";
    nm_hes_texture(nullptr,&d,39,0);
    nm_hes_texture(&state,&d,49,0,0x42475241);
    assert(!sent);
    nm_hes_texture(&state,&d,39,-1);
    d.width=1440;d.height=2304;
    for(unsigned i=0;i<200;++i){
        nm_hes_texture(&state,&d,39,-1);
        nm_hes_texture(&state,&d,49,0,0x42475241);
    }
    d.pixelFormat=MTLPixelFormatRGBA16Float;
    nm_hes_texture(&state,&d,50,0,0x52476841);
    assert(sent==4 && reports==4);
    for(unsigned i=1;i<=48;++i)nm_hes_texture(&state,&d,i,0);
    assert(sent==16 && reports==16);
    for(unsigned i=0;i<50;++i)assert(receive(0x5139)==-1);
    assert(reports==16);
    for(const auto *other:{"Dock","Finder","SystemUIServer","ControlCenter","WallpaperAgent","loginwindow"}){
        caller=other;assert(receive(0x5139)==-1);
    }
    assert(reports==22);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'test'
    subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17','-Wall','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-x','c++','-','-o',exe],input=code,text=True,check=True)
    events=subprocess.check_output([exe],text=True).splitlines()
assert events[:4]==['MARK TEX 1 472c','MARK TEX 1 473c','MARK TEX 1 5139','MARK TEX 1 527b']
assert all(decode(event[5:]) for event in events)
assert all(decode(event[5:]).startswith(name+' ') for event,name in zip(events[16:],CLIENTS[2:],strict=True))
for site in range(1,49):
    assert SITES[site] in decode(f'TEX 1 {0x2000+(site<<8):x}')
for bad in ('TEX 0 473c','TEX 1 2000','TEX 1 513d','TEX 1 5129','TEX 1 5139a','TEX 1 5300'):
    assert decode(bad) is None
print('NativeMetal texture failures, import geometry, process isolation and bounded markers OK')
