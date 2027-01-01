"""Compare HES C-F lane decisions with the .117 ARM64 display driver's data path."""
from pathlib import Path
from hashlib import sha256
import struct
import subprocess
import sys
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM
from unicorn.arm64_const import UC_ARM64_REG_X0 as X, UC_ARM64_REG_FP as FP, UC_ARM64_REG_PC as PC

root=Path(__file__).resolve().parents[2]
fw=root/'private/hes-android/stock-117/tree/vendor_dlkm/lib/modules/msm_drm.ko'
assert sha256(fw.read_bytes()).hexdigest()=='86caa0a2822cc3628d148a3024f3b505e2a6a26623f016d1afb922e5acde9f82'
with fw.open('rb') as f:
    module=ELFFile(f)
    symbol,=module.get_section_by_name('.symtab').get_symbol_by_name('dp_altmode_notify')
    start=symbol['st_value']
    assert start==0x9990 and symbol['st_size']==0x604
    code=module.get_section_by_name('.text').data()[start:start+0x604]
base,obj,payload=0x100000,0x200000,0x201000
m=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
m.mem_map(base,0x1000)
m.mem_map(obj,0x3000)
m.mem_write(base,code)

def run(lo,hi):
    assert start<=lo<hi<=start+len(code)
    m.emu_start(base+lo-start,base+hi-start,count=48)
    assert m.reg_read(PC)==base+hi-start

def stock(pin,reverse):
    m.mem_write(obj,bytes(0x200))
    msg=bytearray(16)
    msg[1]=reverse
    msg[8]=64|pin
    m.mem_write(payload,bytes(msg))
    m.reg_write(FP,obj+0x2f00)
    m.reg_write(X+19,obj)
    m.reg_write(X+26,payload)
    m.reg_write(X+27,0) # No forced USB coexistence override.
    # Execute payload extraction, HPD and multi-function selection. Leave
    # out DRM callbacks, logging and locks, retaining their input registers.
    run(0x99d8,0x99fc)
    run(0x9a30,0x9a50)
    assert bytes(m.mem_read(obj+0x20,2))==b'\x01\x00'
    run(0x9da8,0x9db8)
    run(0x9dd8,0x9dec)
    lanes=struct.unpack('<I',m.mem_read(obj+0xe4,4))[0]
    return pin,reverse,lanes,m.reg_read(X+22)

expected=[stock(p,o) for p in (3,4,5,6) for o in (0,1)]
got=[tuple(map(int,line.split())) for line in subprocess.check_output([sys.argv[1],'--pins'],text=True).splitlines()]
assert expected==got,(expected,got)
print('HES .117 ARM64 DP notification fields, lane count and orientation C/D/E/F match OK')
