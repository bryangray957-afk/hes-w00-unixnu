"""Replay the HES display queue and integer row loop on the linked ARM64 code."""
from bisect import bisect_right
from pathlib import Path
import re
import struct
import subprocess
import sys
from unicorn import (Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_PROT_READ, UC_PROT_WRITE,
                     UC_PROT_EXEC, UC_HOOK_CODE, UC_HOOK_MEM_UNMAPPED)
from unicorn.arm64_const import (UC_ARM64_REG_X0,UC_ARM64_REG_X1,UC_ARM64_REG_X2,UC_ARM64_REG_PC,
                                UC_ARM64_REG_LR,UC_ARM64_REG_SP,UC_CPU_ARM64_MAX)

root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'upstream/kits/XnuPrelink'))
from kc_image import Image


def colors(name):
    text=(root/'upstream/drivers/GopFramebuffer/NativeHalfCodes.h').read_text()
    block=text.split(name+'[255]={',1)[1].split('}',1)[0]
    levels=[int(item,16) for item in re.findall(r'0x[0-9a-f]+',block)]
    assert len(levels)==255 and sorted(levels)==levels
    return bytes(bisect_right(levels,n) if n<=0x7c00 else 0 for n in range(65536))


def queue_state(image,lookup,cleanup):
    """Query twice with active work, then cancel twice. Only xJ1Zsu lacks cleanup."""
    def method(index):
        slot=lookup['__ZTV19NativeLegacyDisplay']+(index+2)*8
        entry=int.from_bytes(image.read(slot,8),'little')
        assert entry>>63 and (entry>>48)&7==1
        return image.base+(entry&0xffffffff)
    query=method(470)
    assert query==lookup['__ZN19NativeLegacyDisplay16opaque470_169538Ev']
    cpu=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
    mask=(1<<44)-1
    high=query&~mask
    obj,stop,top=0x1800000,0x1805000,0x1808000
    cpu.mem_map(obj,top-obj)
    def page(m,kind,at,*ignored):
        base=at&~4095
        assert base>0x100000000
        m.mem_map(base,4096)
        m.mem_write(base,image.read(high|base,4096))
        return True
    cpu.hook_add(UC_HOOK_MEM_UNMAPPED,page)
    # NativeLegacyDisplay, 26C5035r. Exercise both the old eight slots
    # and the 64-entry daily layout, including its last occupied bit.
    slots=any('HesValidatedI' in n and '5resetEv' in n for n in lookup)
    blank='_hes_panel_blanked' in lookup
    fields=[((12216 if slots else 10920)+(24 if blank else 0),8),(9192,8),(9187,1)]
    if blank:
        assert slots
        # HesBlankPace precedes the flip timer. Exercise a deferred head,
        # including the clock, dark state and pending wake.
        cpu.mem_write(obj+12208,struct.pack('<QQBB',19,718,1,1))
    if slots:
        cpu.mem_write(obj+9200,(1).to_bytes(8,'little'))
        cpu.mem_write(obj+9192+63*24,(2).to_bytes(8,'little')*2)
        cpu.mem_write(obj+10736,((1<<63)|1).to_bytes(8,'little'))
    def state():
        def read(off,n=8):
            return int.from_bytes(cpu.mem_read(obj+off,n),'little')
        result=tuple(read(off,n) for off,n in fields)
        if blank:
            assert (read(12208),read(12216),read(12224,2))==(
                (19,718,257) if result[0] else (0,0,0))
        if slots:
            assert read(9200)==result[1] and read(10736)==((1<<63)|1)*result[1]
            assert read(9192+63*24)==read(9200+63*24)==2*result[1]
        return result
    calls=[]
    def stub(m,pc,n,name):
        if name=='_hes_dpu_poll':
            assert m.reg_read(UC_ARM64_REG_X0)==1 and state()==(0,1,1)
        calls.append(name)
        m.reg_write(UC_ARM64_REG_X0,1)
        m.reg_write(UC_ARM64_REG_PC,m.reg_read(UC_ARM64_REG_LR))
    for name in ('_hes_dpu_poll','_snprintf','_hes_record'):
        pc=lookup[name]&mask
        cpu.hook_add(UC_HOOK_CODE,stub,name,pc,pc)
    def invoke(fn,expected,after):
        calls.clear()
        cpu.reg_write(UC_ARM64_REG_X0,obj)
        cpu.reg_write(UC_ARM64_REG_SP,top)
        cpu.reg_write(UC_ARM64_REG_LR,stop)
        cpu.emu_start(fn&mask,stop,count=2048)
        assert cpu.reg_read(UC_ARM64_REG_PC)==stop and calls==expected and state()==after,(calls,state())
    for off,n in fields:cpu.mem_write(obj+off,(1).to_bytes(n,'little'))
    if cleanup is None:
        assert '__ZN19NativeLegacyDisplay16opaque471_150913Ev' not in lookup
        invoke(query,['_hes_dpu_poll'],(0,0,0))
        invoke(query,[],(0,0,0))
        print('xJ1Zsu ARM64 slot 470 drained a pending flip and erased all three fields')
        return
    start,size=cleanup
    assert start==method(471)
    for _ in range(2):
        invoke(query,[],(1,1,1))
        assert cpu.reg_read(UC_ARM64_REG_X0)==0
    def family(m,pc,n,ignored):
        assert m.reg_read(UC_ARM64_REG_X0)==obj and state()==(0,0,0)
        table=lookup['__ZTV25IOMobileFramebufferLegacy']
        slot=table+(471+2)*8
        entry=int.from_bytes(image.read(slot,8),'little')
        assert m.reg_read(UC_ARM64_REG_X0+9)==slot and m.reg_read(UC_ARM64_REG_X0+8)==entry
        assert image.base+(entry&0xffffffff)==lookup['__ZN25IOMobileFramebufferLegacy25clear_up_swap_queue_gatedEv']
        calls.append('family')
        m.reg_write(UC_ARM64_REG_PC,pc+4)
    for j,(insn,) in enumerate(struct.iter_unpack('<I',image.read(start,size))):
        if insn&~1023==0xd73f0800:
            pc=(start&mask)+4*j
            cpu.hook_add(UC_HOOK_CODE,family,None,pc,pc)
    for expect in (['_snprintf','_hes_record','_hes_dpu_poll','family'],['family']):
        invoke(start,expect,(0,0,0))


def run(path, *, reference=False):
    image=Image(path.read_bytes())
    nm=subprocess.check_output(['xcrun','nm','-n',path],text=True)
    syms=[(int(a,16),n) for a,n in re.findall(r'(?m)^([0-9a-f]+) [SsTt] (\S+)$',nm)]
    lookup={n:a for a,n in syms}
    if reference:
        queue_state(image,lookup,None)
        return
    idx,=[i for i,(_,n) in enumerate(syms) if n.startswith('__ZL12hesPackedRow')]
    for name in ('_hes_dpu_submit','_hes_dpu_poll','__ZN19NativeLegacyDisplay11hesPollFlipEv',
                 '__ZN19NativeLegacyDisplay12hesFlipFired','__ZN19NativeLegacyDisplay16opaque470_'):
        assert any(n.startswith(name) for _,n in syms),name
    # disp_has_no_clients_gated queries 470 twice. Exercise that method
    # with inaccessible queue, timer and object memory: it must need none.
    query,=[i for i,(_,n) in enumerate(syms) if n.startswith('__ZN19NativeLegacyDisplay16opaque470_')]
    q=syms[query][0]
    size=syms[query+1][0]-q
    assert 0<size<64, '470 must be a read-only timing query'
    probe=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    probe.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
    probe.mem_map(0x10000,4096)
    probe.mem_write(0x10000,image.read(q,size))
    probe.mem_protect(0x10000,4096,UC_PROT_EXEC|UC_PROT_READ)
    for ptr in (0x80000,0x90000):
        probe.reg_write(UC_ARM64_REG_X0,ptr)
        probe.reg_write(UC_ARM64_REG_LR,0x10800)
        probe.emu_start(0x10000,0x10800,count=16)
        assert probe.reg_read(UC_ARM64_REG_PC)==0x10800 and probe.reg_read(UC_ARM64_REG_X0)==0
    target=lookup['_hes_dpu_poll']
    def calls(i,callee):
        addr=syms[i][0]
        data=image.read(addr,syms[i+1][0]-addr)
        return [j for j in range(0,len(data),4)
                if struct.unpack_from('<I',data,j)[0]==(0x94000000|(((callee-addr-j)//4)&0x3ffffff))]
    for fn in ('__ZN19NativeLegacyDisplay16opaque471_',
               '__ZZN19NativeLegacyDisplay16hesStopFlipTimerEv',
               '__ZN19NativeLegacyDisplay11hesPollFlipEv'):
        matches=[j for j,(_,n) in enumerate(syms) if n.startswith(fn)]
        if len(matches)==2 and 'hesStopFlipTimer' in fn:
            # With the larger stop routine clang emits both the C callback
            # thunk and lambda::operator(). Verify both calls, in order.
            thunk,=[j for j in matches if '8__invoke' in syms[j][1]]
            i,=[j for j in matches if '_clE' in syms[j][1]]
            assert calls(thunk,syms[i][0]),fn
        else:
            i,=matches
        drain=calls(i,target)
        if not drain and ('opaque471_' in fn or 'hesStopFlipTimer' in fn):
            # When the dark queue state is present clang can outline
            # hesCancelFlip. Verify both calls and the existing order.
            cancel,=[j for j,(_,name) in enumerate(syms)
                     if name=='__ZN19NativeLegacyDisplay13hesCancelFlipEv']
            assert calls(cancel,target),fn
            drain=calls(i,syms[cancel][0])
        assert drain,fn
        if 'opaque471_' in fn:
            # The driver drains its current submission, clears local state,
            # then delegates exactly once to the original family cleanup.
            if '_hes_daily_stop' in lookup and '_hes_scanout_requested' in lookup:
                queue_state(image,lookup,(syms[i][0],syms[i+1][0]-syms[i][0]))
            print('HES ARM64 26C5035r timings query 470 and gated cleanup 471 OK')
        if 'hesStopFlipTimer' in fn and '_hes_daily_stop' in nm:
            stop,=[a for a,n in syms if n=='_hes_daily_stop']
            assert any(j<drain[0] for j in calls(i,stop)),fn
    start=syms[idx][0]
    size=syms[idx+1][0]-start
    assert 0<size<4096
    code=image.read(start,size)
    cpu=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
    pc,ret,src,dst,lut=0x100000,0x100ffc,0x200000,0x300000,0x400000
    cpu.mem_map(pc,4096,UC_PROT_EXEC|UC_PROT_READ)
    cpu.mem_map(src,12288,UC_PROT_READ)
    cpu.mem_map(dst,8192,UC_PROT_WRITE)
    cpu.mem_map(lut,65536,UC_PROT_READ)
    cpu.mem_write(pc,code)
    width=1440
    # Place the row at both ends of a guarded mapping. Vary alpha independently
    # and exercise every RGB code on both the mixed and uniform paths.
    for curve in ('kLinear','kEncoded'):
        table=colors(curve)
        cpu.mem_write(lut,table)
        for uniform in (False,True):
            for i,base in enumerate(range(0,65536,width//8 if uniform else width)):
                off=0 if i%2 else 12288-width*8
                pad=0 if i%2 else 8192-width*4
                packed=bytearray()
                expected=bytearray(b'\x5a'*8192)
                for j in range(width):
                    n=(base+(j//8 if uniform else j))&65535
                    g,b,a=65535-n,(n*119)&65535,(n*367)&65535
                    packed+=struct.pack('<4H',n,g,b,a)
                    struct.pack_into('<4B',expected,pad+j*4,table[b],table[g],table[n],255)
                cpu.mem_write(src+off,bytes(packed))
                cpu.mem_write(dst,b'\x5a'*8192)
                for reg,val in ((UC_ARM64_REG_X0,src+off),(UC_ARM64_REG_X1,dst+pad),
                                (UC_ARM64_REG_X2,lut),(UC_ARM64_REG_LR,ret)):
                    cpu.reg_write(reg,val)
                cpu.emu_start(pc,ret,count=60000)
                assert cpu.reg_read(UC_ARM64_REG_PC)==ret
                assert cpu.mem_read(dst,8192)==expected,(curve,uniform,base)
    print(f'Linked ARM64 row ({size} bytes): both curves, all binary16 codes, uniform and mixed groups, guarded rows OK')


if __name__=='__main__':
    if not __debug__:
        raise SystemExit('requires assertions')
    run(Path(sys.argv[1]))
