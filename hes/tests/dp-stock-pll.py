# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Compare HES transmitter writes to the .117 msm_drm on synthetic MMIO."""
from pathlib import Path
import runpy
import struct
import subprocess
import sys
from elftools.elf.elffile import ELFFile

fixture=runpy.run_path(str(Path(__file__).with_name('usb-stock-role.py')))
Replay,drm,root,modules,obj,buf,reg=(fixture[n] for n in ('Replay','drm','root','vendor','obj','buf','reg'))

with (modules/'msm_drm.ko').open('rb') as f:
    elf=ELFFile(f)
    ro=elf.get_section_by_name('.rodata').data()
    syms=elf.get_section_by_name('.symtab')
    # The matching module SHA is checked in the shared fixture. Stub only
    # external logging/global data and the two framework clock requests.
    rel=[(q['r_offset'],syms.get_symbol(q['r_info_sym']).name,q['r_info_type'])
         for q in elf.get_section_by_name('.rela.text').iter_relocations()
         if 0x54820<=q['r_offset']<0x57c50 and q['r_info_type'] in (278,283,286)]
status=list(zip(struct.unpack_from('<5Q',ro,0x5448),struct.unpack_from('<5Q',ro,0x5488),
                struct.unpack_from('<5I',ro,0x5470)))
banks={0x158:0x3c00,0x160:0x3000,0x168:0x3400,0x170:0x3800,0x178:0x4000}

def pll(rate,spare):
    p=Replay(drm,0x54820,0x57c50)
    p.set(1,rate)
    p.qword(obj+8,rate)
    p.qword(obj+0x30,obj)
    p.qword(obj+0x40,buf)
    p.m.mem_write(buf,ro[0x5138:0x5298]) # dp_pll_clock_register_3nm
    p.qword(obj+0x150,obj+0x830)
    for i,(field,off) in enumerate(banks.items()):
        m=obj+0x500+0x20*i
        p.qword(obj+field,m)
        p.qword(m+0x18,reg+off)
    p.qword(obj+0x180,obj+0x800)
    p.qword(obj+0x800,obj+0x820)
    p.mmio.update({0x3cc8:spare,0x3c70:0,0x4000:0x80000000})
    p.hook(0x542f8,p.read)
    p.hook(0x57c50,p.write)
    p.hook(0x54f9c,lambda:p.set(8,buf),False)
    p.hook(0x5486c,lambda:p.set(20,buf),False)
    clocks,checks=[],[]
    for pc,name,typ in rel:
        if 0x54c70<=pc<0x54f68:continue
        if typ==283:
            assert name in ('ipc_log_string','__drm_dev_dbg','get_ipc_log_context',
                            'sde_evtlog_log','clk_set_rate','_printk')
            call=(lambda:clocks.append(p.get(1))) if name=='clk_set_rate' else (lambda:None)
        else:
            assert name in ('sde_dbg_base_evtlog','__drm_debug')
            call=lambda i=drm[pc]&31:p.set(i,0)
        p.hook(pc,call,False)
    def locked():
        field,off,mask=status[p.get(1)]
        checks.append((banks[field]+off,mask))
        p.set(0,1)
    p.hook(0x57dbc,locked)
    p.run(0x54f68,0x57bb0)
    assert p.get(0)==0 and len(p.trace)==58
    assert clocks==[rate//10,rate//(4 if rate==5400000 else 2)]
    p.set(0,obj)
    p.run(0x54820,0x54c70)
    assert checks==[(0x32f0,1),(0x32c8,1),(0x32c8,2),(0x3ce4,1),(0x3ce4,2)]
    return p.trace

def output(r,late=False):
    writer=buf+0x600
    r.word(writer-4,0xdaa2d57d if late else 0x25055c41)
    r.hook(writer,lambda:r.trace.append((r.get(1)-reg+r.get(2),r.get(3))))
    if late:
        r.qword(buf-0x68,writer)
        r.qword(buf-0xc0,reg+0x3c00)
        r.qword(buf-0xb8,reg+0x3400)
        r.qword(buf-0xb0,reg+0x3800)
    else:
        r.qword(obj+0x450,buf)
        r.qword(buf+8,writer)
        r.qword(buf+0x18,buf+0x100)
        for at,off in [(0x20,0x3c00),(0x28,0x3400),(0x30,0x3800)]:
            r.qword(buf+0x100+at,reg+off)

def lane_cfg(n,rev):
    r=Replay(drm,0x18de4,0x18e7c)
    output(r)
    r.set(1,rev);r.set(2,n)
    r.run(0x18de4,0x18e04)
    r.run(0x18e4c,0x18e7c)
    assert r.trace==[(0x3cc8,(0x10<<rev)|n)]
    return r.trace

def late(n,rev):
    r=Replay(drm,0x135fc,0x1392c)
    output(r,True)
    r.set(0,buf);r.set(1,n);r.set(2,rev)
    r.run(0x135fc,0x1376c)
    assert r.get(0)==0x8312b0 # 2000 us
    r.run(0x13770,0x137a4)
    # PHY status word after the 0x18/0x19 edge, sampled separately from
    # prepare. Only take the transmitter path if the ready bit is high.
    r.set(0,2)
    r.run(0x13808,0x1392c)
    assert len(r.trace)==12
    return r.trace

def levels():
    def table(group,name):
        prop=subprocess.check_output(['fdtget','-tx',root/'private/running.dtb',
                '/soc/qcom,dp_display@9ad2000','qcom,'+group+'-'+name])
        values=bytes(int(x,16) for x in prop.split())
        assert len(values)==16
        return values
    return [table(group,name) for group in ('hbr2-3','hbr-rbr')
            for name in ('voltage-swing','pre-emphasis')]
coefficients=levels()

def swing(high,v,p):
    # DT table path of dp_catalog_ctrl_update_vx_px_v420.
    r=Replay(drm,0x18ffc,0x1924c)
    output(r)
    for i,values in enumerate(coefficients):
        r.qword(obj+0x10+i*8,buf+0x200+i*16)
        r.m.mem_write(buf+0x200+i*16,values)
    r.set(26,buf);r.set(21,obj);r.set(22,int(high));r.set(20,v);r.set(19,p)
    r.run(0x18ffc,0x191e0)
    assert len(r.trace)==8
    return r.trace

def aux_clear():
    p=Replay(drm,0x18998,0x18a74)
    p.set(0,0x80000000)
    p.set(20,obj)
    read,write=buf+512,buf+768
    p.qword(obj,read);p.qword(obj+8,write)
    p.qword(obj+0x18,buf);p.qword(obj+0x20,obj)
    p.qword(buf+0x20,reg)
    p.word(read-4,0x254becb8);p.word(write-4,0x25055c41)
    def status():
        assert p.get(1)==reg and p.get(2)==0xe0
        p.set(0,1)
    def pulse():
        assert p.get(1)==reg
        p.trace.append((p.get(2),p.get(3)))
    p.hook(read,status);p.hook(write,pulse)
    p.run(0x18998,0x18a74)
    return p.trace

def main(binary):
    events=subprocess.check_output([binary,'--aux'],text=True).splitlines()
    trace=aux_clear()
    assert [tuple(map(int,x.split())) for x in events]==[(ss,*row) for ss in (0,1) for row in trace]
    print('HES .117 V420 AUX error clear and retry, dedicated and shared lanes OK')
    generated={}
    for row in subprocess.check_output([binary,'--pll'],text=True).splitlines():
        chunks=row.split()
        if chunks[0] in ('PLL','TX'):
            key=(chunks[0],*map(int,chunks[1:]))
            assert key not in generated
            generated[key]=[]
        else:
            off,value=map(lambda x:int(x,16),chunks)
            generated[key].append((off,value))
    def compare(key,expected):
        got=generated.pop(key)
        assert len(got)==len(expected),(key,len(got),len(expected))
        for i,(actual,stock) in enumerate(zip(got,expected)):
            assert actual==stock,(key,i,actual,stock)
    for ri,rate in enumerate((1620000,2700000,5400000)):
        for n in (1,2,4):
            for rev in (0,1):
                cfg=lane_cfg(n,rev)
                compare(('PLL',ri,n,rev),cfg+pll(rate,cfg[0][1])+late(n,rev))
        for v in range(4):
            for p in range(4):
                compare(('TX',ri,v,p),swing(ri==2,v,p) if v+p<=3 else [])
    assert not generated
    print("HES .117 DP 3nm: 18 x 77 ordered writes, five lock checks, 30 V420 levels and 18 invalid pairs OK")

if __name__=='__main__':main(sys.argv[1])
