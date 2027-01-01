#!/usr/bin/env python3
"""Check .117 HnAdjustTags and HES's private NVM upload byte-for-byte."""
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM
from unicorn.arm64_const import UC_ARM64_REG_X0, UC_ARM64_REG_LR

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root/'hes/daily'))
from hamilton import records, tables

if not __debug__:
    raise SystemExit('assertions required')
data, config = records()
hal = (root/'private/hes-android/stock-117/tree/vendor/lib64/hw/android.hardware.bluetooth@1.0-impl-qti.so').read_bytes()
assert hashlib.sha256(hal).hexdigest()=='e1299d97df77ecaeb0a0d0271c1e428acbadb929d233e48ab0979e49c50c2cdc'
u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
u.mem_map(0xdb000,4096)
u.mem_write(0xdb6e0,hal[0xdb6e0:0xdb734])
u.mem_map(0x100000,0x5000)
u.mem_write(0x100000,b''.join(struct.pack('<HBB',*entry) for entry in config))
u.mem_write(0x101000,data)
pos=4
while pos<len(data):
    tag,n=struct.unpack_from('<HH',data,pos)
    pos+=12
    for i,arg in enumerate([0,0x100000,0x101000+pos,n,tag,len(config)]):
        u.reg_write(UC_ARM64_REG_X0+i,arg)
    u.reg_write(UC_ARM64_REG_LR,0xdb740)
    u.emu_start(0xdb6e0,0xdb740,count=6000)
    pos+=n
expected=bytes(u.mem_read(0x101000,len(data)))
assert hashlib.sha256(expected).hexdigest()=='00a470546bb16dd06c958749901e43b9a0e5b8e2dd1564e2eac1012dd6b03dd4'
with tempfile.TemporaryDirectory(prefix='hes-btrf-') as directory:
    work=Path(directory)
    cpp=work/'replay.cpp'
    cpp.write_text('#include <cstdio>\n#include <cstring>\n#include <cassert>\n#include "HesHamilton.h"\n'+tables()+r'''
    int main(){
        uint8_t buf[10140],copy[10140];
        assert(fread(buf,1,sizeof buf,stdin)==sizeof buf);
        assert(!hes::hamiltonRf(buf,sizeof(buf)-1,hesRf117));
        for(const auto &item:hesRf117){
            memcpy(copy,buf,sizeof buf);
            copy[item.pos]^=1;
            assert(!hes::hamiltonRf(copy,sizeof copy,hesRf117));
            copy[item.pos]^=1;
            assert(!memcmp(buf,copy,sizeof buf));
        }
        for(int i=0;i<6;i++)copy[92+i]=uint8_t(i+1);
        assert(hes::hamiltonRf(copy,sizeof copy,hesRf117)==243);
        for(int i=0;i<6;i++)assert(copy[92+i]==i+1);
        assert(hes::hamiltonRf(buf,sizeof buf,hesRf117)==243);
        return fwrite(buf,1,sizeof buf,stdout)==sizeof buf?0:1;
    }
    ''')
    exe=work/'replay'
    subprocess.run(['xcrun','clang++','-std=c++17','-O1','-Wall','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-I'+str(root/'hes/daily'),cpp,'-o',exe],check=True)
    assert subprocess.check_output([exe],input=data)==expected
print('Hamilton .117 HnAdjustTags ARM64 match: 252 overrides, 243 changed bytes, tag 2 preserved')
