# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Offline HES .117 driver traces. The input files are read only.
Only the relevant ARM64 spans run, with synthetic MMIO and sleep callbacks.
No device connection or host mapping is used.
"""
from hashlib import sha256
from pathlib import Path
import struct
import subprocess
import sys
import zlib

from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm64_const import UC_ARM64_REG_X0 as X, UC_ARM64_REG_PC as PC, UC_ARM64_REG_SP as SP, UC_ARM64_REG_LR as LR

root=Path(__file__).resolve().parents[2]
vendor=root/'private/hes-android/stock-117/tree/vendor_dlkm/lib/modules'
def module(name,sha):
    path=vendor/(name+'.ko')
    assert sha256(path.read_bytes()).hexdigest()==sha,path
    with path.open('rb') as f:
        return ELFFile(f).get_section_by_name('.text').data()

with (root/'private/boot-input/boot_a.img').open('rb') as f:
    assert f.read(8)==b'ANDROID!'
    size,=struct.unpack('<I',f.read(4))
    assert size==42781184
    f.seek(4096)
    kernel=f.read(size)
assert sha256(kernel).hexdigest()=='98c094cc62c3abc2bd8928c8b7865a10338d085523ebef4f39e88f76607d811e'
glue=module('dwc3-msm','78addf38f2c3eca929d600d71ef0364b49acf993142bcd6cc05dd35ea2557f22')
phy=module('phy-msm-ssusb-qmp','bac2b7a8b1d2b9306e863010b4585fe154097468083f6a3a52022c29429c2222')
drm=module('msm_drm','86caa0a2822cc3628d148a3024f3b505e2a6a26623f016d1afb922e5acde9f82')

obj,buf,reg=0x4100000,0x4101000,0x5000000
class Replay:
    def __init__(self,data,a,z):
        self.m=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
        self.pages=set()
        for addr in range(a&~4095,z,4096):
            self.map(addr)
        self.m.mem_write(a,data[a:z])
        self.map(obj);self.map(buf);self.map(buf+4096)
        self.m.reg_write(SP,buf+8192-256)
        self.trace=[]
        self.mmio={}
        self.qword(obj+0x450,reg)
        self.qword(obj+0x248,buf)
        self.set(0,obj)
    def map(self,addr):
        page=addr&~4095
        if page not in self.pages:
            self.m.mem_map(page,4096)
            self.pages.add(page)
    def qword(self,addr,val):
        self.m.mem_write(addr,struct.pack('<Q',val))
    def word(self,addr,*v):
        self.m.mem_write(addr,struct.pack('<%dI'%len(v),*v))
    def u32(self,addr):
        return struct.unpack('<I',self.m.mem_read(addr,4))[0]
    def set(self,i,v):
        self.m.reg_write(X+i,v)
    def get(self,i):
        return self.m.reg_read(X+i)
    def hook(self,pc,call,external=True):
        self.map(pc)
        def step(m,address,size,user):
            call()
            m.reg_write(PC,m.reg_read(LR) if external else address+4)
        self.m.hook_add(UC_HOOK_CODE,step,begin=pc,end=pc)
    def read(self):
        self.set(0,self.mmio[self.get(0)-reg])
    def write(self):
        off=self.get(1)-reg
        val=self.get(0)&0xffffffff
        self.trace.append((off,val))
        self.mmio[off]=val
    def run(self,a,z):
        self.m.emu_start(a,z,count=100000)
        assert self.m.reg_read(PC)==z,hex(self.m.reg_read(PC))

def cleanup(halt,count):
    r=Replay(kernel,0xd13b04,0xd13bc4)
    r.word(buf+20,140)
    r.mmio={0x60c:halt<<22,0x30c:count}
    r.hook(0xe26fc,r.read);r.hook(0xbe3f4,r.write)
    r.run(0xd13b04,0xd13bc4)
    assert r.u32(buf+20)==(0 if halt else 140)
    assert r.trace==([(0x300,0),(0x304,0),(0x308,1<<31),(0x30c,count)] if halt else [])

def stop(after, live=False):
    r=Replay(kernel,0xd241a0,0xd24530)
    r.set(19,obj);r.set(20,0)
    r.mmio={0x100:0x160,0x604:0x800801e1,0x60c:0}
    polls=0
    def delay():
        nonlocal polls
        assert (r.get(0),r.get(1),r.get(2))==(1000,2000,2)
        polls+=1
        if live:r.mmio[0x60c]=(polls*0x3011d)&0x3fffff
        if polls==after:r.mmio[0x60c]|=1<<22
    r.hook(0xe2678,r.read);r.hook(0xbe378,r.write)
    r.hook(0x12f59d0,delay)
    r.run(0xd241a0,0xd24530)
    assert r.trace==[(0x100,0x20),(0x604,0x80001),(0x100,0x160)]
    assert polls==(after or 2000) and (r.get(0)==0)==bool(after)

def ep0_wait(phase):
    cfg=zlib.decompress(kernel[kernel.index(b'IKCFG_ST')+8:],31).splitlines()
    assert b'CONFIG_HZ=250' in cfg
    r=Replay(kernel,0xd1f6c8,0xd1f6e8)
    r.set(19,obj);r.word(obj+0x514,phase)
    def wait():
        assert r.get(0)==obj+0x118
        r.trace.append(r.get(1)*1000//250)
        r.set(0,1)
    r.hook(0x12fbd18,wait)
    r.run(0xd1f6c8,0xd1f6e8)
    assert r.trace==([] if phase==1 else [500])

def disconnect(after):
    r=Replay(glue,0x9328,0x9348)
    r.set(20,obj);r.word(obj+0x588,1)
    def sleep():
        r.trace.append(r.get(0))
        if len(r.trace)==after:r.word(obj+0x588,0)
    r.hook(0x9338,sleep,False)
    r.run(0x9328,0x9348)
    assert r.trace==[20]*(after or 99)

def control(direction,resource):
    r=Replay(kernel,0xd24fc8,0xd2501c)
    r.set(19,obj);r.set(1,obj)
    r.word(obj+0xac,resource)
    r.m.mem_write(obj+0xaa,bytes([direction]))
    r.hook(0xd1d7bc,lambda:(r.trace.append(r.get(1)),r.set(0,0)))
    r.run(0xd24fc8,0xd2501c)
    assert r.trace==([0x108|(resource<<16)] if resource or not direction else [])
    assert r.u32(obj+0xac)==0

def wrapper(enable):
    r=Replay(glue,0x90ac,0x93f4)
    r.set(19,obj);r.qword(obj+8,reg);r.word(obj+0x508,5)
    r.mmio={0xf8810:0x10000042,0xf8830:0x22}
    if not enable:
        r.mmio[0xf8810]|=1<<20;r.mmio[0xf8830]|=1<<24
    r.hook(0x4b94,r.read);r.hook(0x4c14,r.write)
    if enable:r.run(0x92f0,0x93f4)
    else:r.run(0x90ac,0x90fc)
    assert r.trace==[(0xf8810,0x10000042|(enable<<20)),(0xf8830,0x22|(enable<<24))],r.trace

def host_quirks():
    # Replay the .117 DWC_usb31 revision tests on both sides of the
    # role-switch callback. MMIO belongs to this in-memory model only.
    expected=[]
    for rev in (0x3136302a,0x31373029,0x3137302a,0x3139302a,0x3230302a):
        for g3 in (0x87002004,0x87012004):
            r=Replay(glue,0x89ec,0x8bf0)
            r.set(19,obj);r.set(20,buf);r.qword(obj+8,reg)
            r.word(buf+0x504,0x3331,rev)
            r.mmio={0xc11c:0x8d675e01,0xc60c:g3,0xd010:0xab12cd78}
            r.hook(0x4b94,r.read);r.hook(0x4c14,r.write)
            r.run(0x89ec,0x8a5c)
            r.run(0x8b84,0x8bf0)
            assert [a for a,_ in r.trace]==([0xc11c,0xc60c] if rev>=0x3137302a else [])+(
                [0xd010,0xd010] if rev==0x3137302a else [])
            expected.append((rev,r.mmio[0xc11c]&0xe00000,r.mmio[0xc60c],r.mmio[0xd010]))
    return expected

def dp_only(rev):
    r=Replay(drm,0x114c0,0x11654)
    r.set(19,buf);r.set(20,reg);r.set(21,buf-0xe8);r.set(22,rev)
    # A local stand-in for the catalog's typed register write function.
    writer=buf+512
    r.qword(buf-0x68,writer)
    r.word(writer-4,0xdaa2d57d)
    r.hook(writer,lambda:r.trace.append((r.get(2),r.get(3))))
    r.run(0x114c0,0x11654)
    assert r.trace==[(0x1c,10),(0,2),(4,1),(16,2|rev),(12,0),(4,0),(8,1),(0x1c,0)]

def tuning(key):
    prop=subprocess.check_output(['fdtget','-tx',root/'private/running.dtb','/soc/ssphy@88e8000',key])
    return [int(x,16) for x in prop.split()]

def qmp(rev,offsets,table):
    r=Replay(phy,0xc04,0xf74)
    r.set(19,obj)
    r.word(obj+0x10,4<<rev)
    r.qword(obj+0x170,reg);r.qword(obj+0x228,buf);r.qword(obj+0x238,buf+512)
    r.word(obj+0x240,len(table),2)
    r.word(buf,*offsets);r.word(buf+512,*table)
    r.mmio={0x1e14:64}
    r.hook(0x1c98,r.write);r.hook(0x1d10,r.read)
    r.hook(0xda4,lambda:None,False) # module logging
    waits=0
    def delay():
        nonlocal waits
        assert (r.get(0),r.get(1),r.get(2))==(1,2,2)
        waits+=1
        if waits==999:r.mmio[0x1e14]=0
    r.hook(0xf24,delay,False)
    r.run(0xc04,0xf74)
    assert waits==999
    assert len(r.trace)==178 and r.trace[-2:]==[(0x1e00,0),(0x1e44,3)]
    return r.trace

def qmp_suspend(rev,offsets):
    r=Replay(phy,0x12f0,0x134c)
    r.set(19,obj)
    r.word(obj+0x10,4<<rev)
    r.word(obj+0x244,2)
    r.qword(obj+0x170,reg);r.qword(obj+0x228,buf)
    r.word(buf,*offsets)
    r.hook(0x1c98,r.write);r.hook(0x1d10,r.read)
    r.run(0x12f0,0x134c)
    assert r.trace==[(0,1),(0x1e40,0)],r.trace
    return r.trace

def pipe_clock():
    # Match the clock data actually passed to clk_branch_toggle on HES.
    # The AUX and COM_AUX clocks have different tables. Do not use this
    # delay-only rule for other branches, for the PLL or the live PCS.
    boot=vendor.parents[2]/'vendor_boot_a/lib/modules'
    gcc=(boot/'gcc-canoe.ko').read_bytes()
    clocks=(boot/'clk-qcom.ko').read_bytes()
    assert sha256(gcc).hexdigest()=='34bce05f68155474d547dbf69f87fba4ab6b293ec054e4d2fbbc5c31fa6e9eb4'
    assert sha256(clocks).hexdigest()=='8f3cb591df4d11db0a65a22d51d02150e020b1905241eaf7fc9784648a74b423'
    from io import BytesIO
    elf=ELFFile(BytesIO(gcc))
    sym,=elf.get_section_by_name('.symtab').get_symbol_by_name('gcc_usb3_prim_phy_pipe_clk')
    branch=elf.get_section(sym['st_shndx']).data()[sym['st_value']:sym['st_value']+sym['st_size']]
    assert struct.unpack_from('<IIBBB',branch)==(0x39070,0x39070,1,0,2)
    assert struct.unpack_from('<II',branch,0x30)==(0x39070,1)
    parents=elf.get_section_by_name('.rodata').data()[0x33b8:0x33bc]
    names=elf.get_section_by_name('.rodata.str1.1').data()
    assert parents==bytes([12,0,0,2])
    assert [names[i:].split(b'\0')[0] for i in (0xbee,0x941)]==[
        b'usb3_phy_wrapper_gcc_usb30_pipe_clk',b'bi_tcxo']
    text=ELFFile(BytesIO(clocks)).get_section_by_name('.text').data()
    for on in (0,1):
        for hwcg in (0,2,1<<31,(1<<31)|2):
            # Start right after the branch function's stack prologue.
            r=Replay(text,0x7974,0x7aa4)
            r.m.mem_write(obj,branch)
            r.set(0,obj+16);r.set(1,on);r.set(19,on)
            calls=[]
            def gate():
                assert r.get(0)==obj+16
                calls.append('gate')
                r.set(0,0)
            def read():
                assert r.get(1)==0x39070
                calls.append('read')
                r.word(r.get(2),hwcg|on)
                r.set(0,0)
            def delay():
                assert r.get(0)==10*4295
                calls.append('10us')
            r.hook(0x7980 if on else 0x798c,gate,False)
            r.hook(0x79bc,read,False)
            r.hook(0x7a9c,delay,False)
            r.run(0x7974,0x7aa4)
            assert calls==['gate','read']+([] if hwcg&2 else ['10us'])
    print('HES .117 GCC PIPE on/off: HWCG or 10 us, independent of CLK_OFF, parent map 0/2 OK')

def selftest():
    pipe_clock()
    host=host_quirks()
    for on in (0,1):
        for count in (0,4,4096):cleanup(on,count)
        for res in (0,1,127):control(on,res)
        wrapper(on);dp_only(on)
    for phase in (1,2,3):ep0_wait(phase)
    for after in (1,9,99,0):disconnect(after)
    for after in (1,28,1999,0):
        stop(after)
        stop(after,True)
    offsets=tuning('qcom,qmp-phy-reg-offset')
    table=tuning('qcom,qmp-phy-init-seq')
    assert len(offsets)==13 and len(table)==332
    traces=[qmp(rev,offsets,table) for rev in range(2)]
    parked=[qmp_suspend(rev,offsets) for rev in range(2)]
    if len(sys.argv)>1:
        entries=subprocess.check_output([sys.argv[1],'--trace','host','revision'],text=True).splitlines()
        assert [tuple(map(int,line.split())) for line in entries]==host
        print('HES .117 host GUCTL1, GUCTL3, D010: five revisions, preset bits and gadget restore OK')
        entries=subprocess.check_output([sys.argv[1],'--trace'],text=True).splitlines()
        actual=[tuple(map(int,line.split())) for line in entries]
        expected=[(rev,off,v) for rev,trace in enumerate(traces) for off,v in trace]
        assert actual==expected,(len(actual),len(expected),next(((a,e) for a,e in zip(actual,expected) if a!=e),None))
        print('HES .117 vs production QMP: exact MMIO sequence, 178 writes per orientation OK')
        entries=subprocess.check_output([sys.argv[1],'--trace','suspend'],text=True).splitlines()
        actual=[tuple(map(int,line.split())) for line in entries]
        assert actual==[(rev,off,val) for rev,trace in enumerate(parked) for off,val in trace]
        print('HES .117 unplug: USB-only MODE before PCS power-down, CC1/CC2 OK')
    print('HES .117 ARM64 HS/SS signaling, EP0, RUN_STOP, masked ring and DP-only reset CC1/CC2 OK')

if __name__=='__main__':selftest()
