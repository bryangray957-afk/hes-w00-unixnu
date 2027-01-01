#!/usr/bin/env python3
"""Replay .117 motion serializers and consume their bytes in the production decoder."""
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unicorn as uc
from unicorn import arm64_const as arm

root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'hes/daily'))
from rgb import libraries,stock

_,proto=libraries()
hal=(stock/'tree/vendor/lib64/sensors.qsh.so').read_bytes()
assert hashlib.sha256(hal).hexdigest()=='754e3aa0fe40d16e00623fb00eca71d0b92d650fcc0dff01777613785094bff9'
# Both real Android handlers dispatch 1025 and use the first three floats.
for check,loads in [(0x696b4,(0x69870,0x69898,0x698b8)),(0x7ac10,(0x7adc4,0x7adf4,0x7ae14))]:
    assert struct.unpack_from('<I',hal,check)[0]==0x7110051f
    for i,pc in enumerate(loads):
        assert struct.unpack_from('<I',hal,pc)[0]==0xbd400100+i*1024
obj=0x400000
buf=obj+0x1000
stream=buf+0x2000
end=0x500000
m=uc.Uc(uc.UC_ARCH_ARM64,uc.UC_MODE_ARM)
for addr,n in [(0x12b000,0x2000),(0x16e000,0x1000)]:
    m.mem_map(addr,n)
    m.mem_write(addr,proto[addr:addr+n])
m.mem_map(obj,0x10000)
def put(offset,fmt,*values):
    m.mem_write(obj+offset,struct.pack('<'+fmt,*values))
def encode(pc,vtable,flags,data):
    m.mem_write(obj,bytes(0x4000))
    m.mem_write(stream,struct.pack('<Q',buf+1024))
    put(0,'Q',vtable)
    put(16,'I',flags)
    if pc==0x12b6ac:
        put(24,'f',data)
    elif pc==0x12c1e4:
        values,status=data
        put(24,'IIQI',len(values),len(values),obj+256,status)
        put(256,str(len(values))+'f',*values)
    else:
        assert pc==0x16e7b0
        assert len(data)<128
        put(24,'QQI',obj+160,12345678,1025)
        put(160,'QQQ',257,len(data),obj+256)
        m.mem_write(obj+256,data)
    for reg,val in ((arm.UC_ARM64_REG_SP,obj+0xf000),(arm.UC_ARM64_REG_X0,obj),
                    (arm.UC_ARM64_REG_X1,buf),(arm.UC_ARM64_REG_X2,stream),(arm.UC_ARM64_REG_LR,end)):
        m.reg_write(reg,val)
    if pc==0x16e7b0:
        m.emu_start(pc,0x16e8c0,count=200)
        assert m.reg_read(arm.UC_ARM64_REG_PC)==0x16e8c0
        dst,src,size=(m.reg_read(r) for r in (arm.UC_ARM64_REG_X0,arm.UC_ARM64_REG_X1,arm.UC_ARM64_REG_X2))
        assert (dst,src,size)==(buf+16,obj+256,len(data))
        m.mem_write(dst,bytes(m.mem_read(src,size)))  # memcpy@plt
        pc=0x16e8c4
    m.emu_start(pc,end,count=3000)
    assert m.reg_read(arm.UC_ARM64_REG_PC)==end
    n=m.reg_read(arm.UC_ARM64_REG_X0)-buf
    assert 0<n<256
    return bytes(m.mem_read(buf,n))
def varint(x):
    return bytes([x]) if x<128 else bytes([128|(x&127)])+varint(x>>7)
def segment(k,b):return bytes([8*k+2])+varint(len(b))+b
suid=struct.pack('<BQBQ',9,0x1234,17,0x5678)
expected=bytearray()
for hz in (20,50,100):
    cfg=encode(0x12b6ac,0x2580f0,1,hz)
    assert cfg==struct.pack('<Bf',13,hz)
    body=segment(1,suid)+struct.pack('<BI',21,513)+segment(3,bytes.fromhex('08011000'))+segment(4,segment(2,cfg))
    expected.extend(struct.pack('<BHHHBHH',0,7,32,len(body)+5,1,len(body)+2,len(body))+body)
stream_in=bytearray()
for count in (3,4,6):
    for status in range(4):
        values=[0.0,1.0,-9.80665,44.0,1.25,0.0][:count]
        data=encode(0x12c1e4,0x258170,1,(values,status))
        assert data==b''.join(struct.pack('<Bf',13,x) for x in values)+bytes([16,status])
        event=encode(0x16e7b0,0x259f70,7,data)
        assert event==struct.pack('<BIBQ',13,1025,17,12345678)+segment(3,data)
        for n in (1,8,33,64,256):
            body=segment(1,suid)+segment(2,event)*n
            tlv=struct.pack('<BHQBHH',1,8,123,2,len(body)+2,len(body))+body
            msg=struct.pack('<BHHH',4,0,0x21 if n<33 else 0x22,len(tlv))+tlv
            stream_in.extend(struct.pack('<H',len(msg))+msg)
with tempfile.TemporaryDirectory() as temp:
    exe=Path(temp)/'fixture'
    subprocess.run(['xcrun','clang++','-O1','-Wall','-Wextra','-Werror','-std=c++17',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(root/'hes/daily'),'-I'+str(root/'sheng/package'),
            '-xc++','-','-o',exe],input=b'''
#include "HesMotionWire.h"
#include <cstdio>
#include <initializer_list>
using namespace hes::motion;
int main(){
    uint8_t wire[hes::sns::wireLimit];
    for(unsigned us:{50000u,20000u,10000u}){
        size_t n=encode(Accel,Op::Start,{0x1234,0x5678},us,7,wire,sizeof wire);
        if(!n || fwrite(wire,1,n,stdout)!=n)return 1;
    }
    unsigned seen=0;
    uint16_t n;
    while(fread(&n,2,1,stdin)==1){
        if(n>sizeof wire || fread(wire,1,n,stdin)!=n)return 2;
        for(unsigned k=0;k<Count;k++){
            Message m{};
            if(!decode(k,wire,n,m) || !m.ready || m.fault || m.src.low!=0x1234 || m.src.high!=0x5678 ||
               m.sample.v[0] || m.sample.v[1]!=(k?57296:102) || m.sample.v[2]!=(k?-561880:-1000))
                return 10+seen;
        }
        ++seen;
    }
    return seen==60?0:3;
}
''',check=True)
    got=subprocess.check_output([exe],input=stream_in)
    assert got==expected
print('HES .117 motion: 3 configuration rates, 60 batches per axis group (up to 256 events), 4 accuracies and extended events OK')
