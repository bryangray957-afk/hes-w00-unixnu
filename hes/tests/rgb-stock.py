#!/usr/bin/env python3
"""Compare HES discovery, suspend fields, error indications and lighting payloads with .117."""
from pathlib import Path
import struct,sys,subprocess,tempfile
import unicorn as uc
from unicorn import arm64_const as ar
root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'hes/daily'))
from rgb import libraries
hal,proto=libraries()
obj=0x400000
buf=obj+0x1000
stream=buf+0x2000
end=0x500000
m=uc.Uc(uc.UC_ARCH_ARM64,uc.UC_MODE_ARM)
m.mem_map(0x23f000,0x6000)
m.mem_write(0x23f000,proto[0x23f000:0x245000])
m.mem_map(obj,0x10000)
def put(offset,fmt,*values):
    m.mem_write(obj+offset,struct.pack('<'+fmt,*values))
m.mem_map(0x162000,0xd000)
m.mem_write(0x162000,proto[0x162000:0x16f000])
def message(pc,vtable,mask,payload):
    m.mem_write(obj,bytes(0x4000))
    m.mem_write(stream,struct.pack('<Q',buf+1024))
    put(0,'Q',vtable+16)
    put(16,'I',mask)
    if pc==0x1675dc:
        put(24,'QBB',obj+160,1,1)
        put(160,'B',2*len(payload))
        m.mem_write(obj+161,payload)
    elif pc==0x16b7e4:
        put(40,'II',0,1)
    else:
        put(24,'I',payload)
    for reg,val in ((ar.UC_ARM64_REG_SP,obj+0xf000),(ar.UC_ARM64_REG_X0,obj),
                    (ar.UC_ARM64_REG_X1,buf),(ar.UC_ARM64_REG_X2,stream),(ar.UC_ARM64_REG_LR,end)):
        m.reg_write(reg,val)
    if pc==0x1675dc:
        m.emu_start(pc,0x167680,count=200)
        assert m.reg_read(ar.UC_ARM64_REG_PC)==0x167680
        dst,src,size=(m.reg_read(r) for r in (ar.UC_ARM64_REG_X0,ar.UC_ARM64_REG_X1,ar.UC_ARM64_REG_X2))
        assert (dst,src,size)==(buf+2,obj+161,len(payload))
        m.mem_write(dst,bytes(m.mem_read(src,size)))  # memcpy@plt
        pc=0x167684
    m.emu_start(pc,end,count=3000)
    assert m.reg_read(ar.UC_ARM64_REG_PC)==end
    n=m.reg_read(ar.UC_ARM64_REG_X0)-buf
    assert 0<n<128,n
    return bytes(m.mem_read(buf,n))
def encode(light,color,loops,mode):
    m.mem_write(obj,bytes(0x4000))
    m.mem_write(stream,struct.pack('<Q',buf+1024))
    if mode<=1:
        pc=0x23faa0
        put(0,'Q',0x25f7f0)
        put(16,'I',63)
        put(24,'6I',light,color,0,0,0,0)
    else:
        pc=0x243374
        put(0,'Q',0x25f970)
        put(16,'I',31)
        zone=light-1000
        colors=[0, color,0]
        if mode==3:colors=[color if i%6==zone else 0 for i in range(7)]
        if mode==4:
            wheel=[0xe03848,0xf58a2c,0xe0d036,0x36d980,0x3694ed,0x9e54e4]
            colors=[0xff000000|wheel[(zone+i)%6] for i in range(7)]
        n=len(colors)
        put(24,'IIQIIQ',n,n,obj+256,n,n,obj+512)
        put(256,str(n)+'I',*colors)
        put(512,str(n)+'I',*range(0,61,60//(n-1)))
        put(56,'5I',light,loops,1,33,1)
    for reg,val in ((ar.UC_ARM64_REG_SP,obj+0xf000),(ar.UC_ARM64_REG_X0,obj),
                    (ar.UC_ARM64_REG_X1,buf),(ar.UC_ARM64_REG_X2,stream),(ar.UC_ARM64_REG_LR,end)):
        m.reg_write(reg,val)
    m.emu_start(pc,end,count=3000)
    assert m.reg_read(ar.UC_ARM64_REG_PC)==end
    n=m.reg_read(ar.UC_ARM64_REG_X0)-buf
    assert 0<n<128,n
    return bytes(m.mem_read(buf,n))
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'test'
    subprocess.run(['xcrun','clang++','-O1','-Wall','-Wextra','-Werror','-std=c++17',
            '-I'+str(root/'hes/daily'),'-I'+str(root/'sheng/package'),
            '-xc++','-','-o',exe],input=b'''
#include "HesRgbWire.h"
#include <cstdio>
int main(){
    using namespace hes::rgb;
    const Op jobs[]={Op::Registry,Op::Lookup,Op::State};
    for(auto op:jobs){
        Packet packet;
        Action job{op,{0x1122,0x3344},{HesRgbSolid,1,0x248ace,0},0,5};
        size_t k=packet.encode(job);
        if(!k || k>255 || putchar(int(k))==EOF || fwrite(packet.wire,1,k,stdout)!=k)return 2;
    }
    for(unsigned mode=0;mode<=4;++mode){
        const HesRgbRequest r={mode,63,mode && mode!=4?0x248aceu:0u,mode>1?3u:0u};
        uint8_t data[960];
        for(unsigned i=0;i<(mode<2?6u:1u);i++){
            auto n=mode<2?hes::rgb::state(r,i,data,sizeof data):hes::rgb::effects(r,data,sizeof data);
            if(!n || fwrite(data,1,n,stdout)!=n)return 1;
        }
    }
}
''',check=True)
    actual=subprocess.check_output([exe])
suspend=message(0x16b7e4,0x259e60,3,0)
assert suspend==bytes.fromhex('08011000')
def segment(field,b):
    assert len(b)<128
    return bytes([field*8+2,len(b)])+b
for msg in (b'registry',b'honor_rgb_light',b''):
    if msg:
        part=message(0x1675dc,0x259c60,7,msg)
        lo=hi=0xabababababababab
        command=512
    else:
        part=encode(1000,0xff248ace,0,1)
        lo,hi,command=0x1122,0x3344,0x515
    suid=struct.pack('<BQBQ',9,lo,17,hi)
    pb=(segment(1,suid)+struct.pack('<BI',21,command)+segment(3,suspend)+
        segment(4,segment(2,part)))
    wire=struct.pack('<BHHHBHH',0,5,32,len(pb)+5,1,len(pb)+2,len(pb))+pb
    size=actual[0]
    assert wire==actual[1:1+size],(msg,wire.hex(),actual[1:1+size].hex())
    actual=actual[size+1:]
for value in range(8):
    assert message(0x16314c,0x2599e0,1,value)==bytes((8,value))
print('HES .117 SUID subscriptions, suspend fields, state envelope and 8 error indications OK')
expected=bytearray()
for mode in range(5):
    for zone in range(6):
        x=encode(1000+zone,0xff248ace if mode else 0,3,mode)
        if mode>1:expected.extend((10,len(x)))
        expected.extend(x)
if actual!=expected:
    i=next((i for i,(x,y) in enumerate(zip(actual,expected)) if x!=y),min(len(actual),len(expected)))
    raise AssertionError((i,actual[i:i+32].hex(),expected[i:i+32].hex()))
print('HES .117 ARM64 RGB state and effects: 30 zone/mode messages,',len(actual),'bytes match')
