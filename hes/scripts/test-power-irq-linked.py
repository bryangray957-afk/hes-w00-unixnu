"""Replay HES GX MMIO and GIC IRQ handling in the linked arm64e kernel."""
from pathlib import Path
import os
import re
import struct
import subprocess
import sys
from unicorn import (Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_READ,
                     UC_HOOK_MEM_WRITE, UC_HOOK_MEM_UNMAPPED, UC_MEM_WRITE)
from unicorn.arm64_const import (UC_ARM64_REG_X0 as X, UC_ARM64_REG_LR as LR, UC_ARM64_REG_SP as SP,
                                 UC_ARM64_REG_PC as PC, UC_CPU_ARM64_MAX)

sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'upstream/kits/XnuPrelink'))
from kc_image import Image
from hes_macho_pages import page_data
if not __debug__:raise SystemExit('requires assertions')
path=Path(sys.argv[1])
kc=Image(path.read_bytes())
nm=subprocess.check_output(['xcrun','nm','-n',path],text=True)
symbols={n:int(a,16) for a,n in re.findall(r'(?m)^([0-9a-f]+) [SsTtBbDd] (\S+)$',nm)}
mask=(1<<44)-1
high=symbols['_hes_irq_drain']&~mask
s={n:v&mask for n,v in symbols.items() if v&~mask==high}
cpu=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
mapped=set()
def page(at):
    base=at&~4095
    if base in mapped:return
    assert base>=0x100000000,hex(at)
    cpu.mem_map(base,4096)
    cpu.mem_write(base,page_data(kc,high|base))
    mapped.add(base)
def miss(m,kind,at,*args):
    page(at)
    return True
cpu.hook_add(UC_HOOK_MEM_UNMAPPED,miss)
obj,gx,dist,done,stack=[0x4000000+i*4096 for i in range(5)]
cpu.mem_map(obj,stack-obj)
def put(at,x,n=4):
    if at>=stack:
        page(at)
        if (at&4095)+n>4096:page(at+n-1)
    cpu.mem_write(at,x.to_bytes(n,'little'))
def get(at,n=4):return int.from_bytes(cpu.mem_read(at,n),'little')
def run(at,a,b=0,limit=256):
    cpu.reg_write(SP,stack)
    cpu.reg_write(LR,done)
    cpu.reg_write(X,a)
    cpu.reg_write(X+1,b)
    cpu.emu_start(at,done,count=limit)
    assert cpu.reg_read(PC)==done and cpu.reg_read(SP)==stack
    return cpu.reg_read(X)

# M6 snapshot and GX window in the target kernel's ABI. Only model
# the register pair, never call out to a host implementation of configure.
configure,=[v for n,v in s.items() if n.startswith('__ZN5HesGxL9configure')]
power=s['__ZN12_GLOBAL__N_13gM6E']+0x56c
window=s['__ZN12_GLOBAL__N_18gWindowsE']+0x68
def mmio(m,kind,at,n,x,_):
    assert n==4
    accesses.append(('W' if kind==UC_MEM_WRITE else 'R',at-gx))
    if kind==UC_MEM_WRITE:
        assert x==want and at==gx+0x24
    elif at==gx+0x24 and fault:
        put(at,fault)
cpu.hook_add(UC_HOOK_MEM_READ|UC_HOOK_MEM_WRITE,mmio,begin=gx,end=gx+4095)
off,on,cfg=0x4a004326,0xca004326,0x19000
want=(on&~0xfff800)|0x22f800
rw=[('W',36),('R',36),('R',40)]
scenarios=[
    (0,0,on,cfg,44,0,0,[]),(1,1,on,cfg,44,0,0,[]),(1,2,on,cfg,44,0,0,[]),
    (1,0,off,cfg,44,0,0,[]),(1,0,on|1,cfg,44,0,0,[]),(1,0,on,0,44,0,0,[]),
    (1,0,on,0xffffffff,44,0,0,[]),(1,0,0xffffffff,cfg,44,0,0,[]),
    (1,0,want,cfg,44,0,1,[]),(1,0,on,cfg,44,0,2,rw),(1,0,on,cfg,39,0,3,[]),
    (1,0,on,cfg,40,0,4,rw[:2]),(1,0,on,cfg,44,0xffffffff,5,rw),
    (1,0,on,cfg,44,want|1,5,rw),(1,0,on,cfg,44,want&0x7fffffff,5,rw),
    (1,0,on,cfg,44,on,5,rw)]
for ack,status,word,config,size,fault,result,trace in scenarios:
    accesses=[]
    put(window,size,8)
    put(window+16,gx,8)
    put(power,word)
    put(power+4,config)
    put(gx+36,word)
    put(gx+40,config)
    assert run(configure,ack,status)==result and accesses==trace,(result,accesses)
    if result==2:assert get(power)==get(gx+36)==want and get(power+4)==cfg
print(f'HES ARM64 GX GPU_SET, wait fields, readback and MMIO errors: {len(scenarios)} cases OK')

def frame_vote():
    # The compiler specializes sampleFrame on the one gated primary
    # HesFrameFlow object. The new ABI passes the complete Pending record
    # in x1 so a validated request can still carry a GPU retry.
    record='__ZN12HesFrameFlow11sampleFrameEyRKNS_7PendingE'
    queued=record in s
    sample=s[record if queued else '__ZN12HesFrameFlow11sampleFrameEyy']
    # The daily client path adds five vote counters and one client
    # counter before asyncBase. IRQ timing adds four uint64_t counters
    # and one padded valid flag. The jitter fields precede doneBase.
    client='_hes_client_async_issued' in s
    votes='_hes_retire_votes' in s
    irq='_hes_hfi_sequence' in s
    last=s['__ZL7hesFlow']+200+(24 if votes else 0)+(40 if irq else 0)+(8 if queued else 0)
    done=last+72+((32 if queued else 16) if client else 0)
    streak=done+24
    stats=s['_hes_async_stats']
    stamp=s['_hes_gpu_frame_stamp']
    at=s['_absolutetime_to_nanoseconds']
    def convert(m,pc,size,_):
        put(m.reg_read(X+1),m.reg_read(X)*125//3,8)
        m.reg_write(PC,m.reg_read(LR))
    hook=cpu.hook_add(UC_HOOK_CODE,convert,None,at,at)
    pending=obj+0x800
    def measure(now,span,ready,delay):
        validated=now+int(not ready)
        if queued:
            put(pending+8,validated,8)
            put(pending+16,now+(delay or span//2),8)
            put(pending+40,int(bool(delay)),1)
        run(sample,now+span,pending if queued else validated)
    total=triggered=0
    extended=os.getenv('HES_FRAME_VOTE_V1')!='1'
    for span in (299999,300000,480000,960000,1080000,1080001,1776000,2160000,2160001):
        for work in (95999,96000,120000,216000,span//2-1,span//2,span+1):
            for wait in (71999,72000,span//2-1,span//2,span*2,span*2+1):
                for count in (0,1,4,5):
                    cases=[(60,False,0),(120,True,0),(120,False,0)]
                    if queued:cases.extend([(120,True,95999),(120,True,96000),(60,True,96000)])
                    for hz,ready,delay in cases:
                        matches=span<=1080000 or (extended and span<=2160000 and
                                                 min(work,wait)>=span//2)
                        maxwork=span*2 if ready and count>1 else span
                        expected=(hz==120 and (not ready or delay>=96000) and 300000<=span and matches and
                                  1<=count<=4 and max(96000,span//5)<=work<=maxwork and
                                  72000<=wait<=2*span)
                        put(stamp,0,8)
                        put(last+40,hz)
                        put(done,0,36)
                        now=24000000
                        for index in range(1,5):
                            put(last,now,8)
                            for i,value in ((1,count),(3,work),(5,wait)):
                                put(stats+i*8,index*value,8)
                            measure(now,span,ready,delay)
                            now+=span
                            assert get(streak)==(min(3,index) if expected else 0)
                            assert get(stamp,8)==(now if expected and index>=3 else 0)
                            total+=1
                            triggered+=int(get(stamp,8)!=0)
                        # The next frame has no new completion. A stale
                        # cumulative total must not republish the stamp.
                        put(last,now,8)
                        before=get(stamp,8)
                        measure(now,span,False,0)
                        assert not get(streak) and get(stamp,8)==before
                        total+=1
    cpu.hook_del(hook)
    assert 0<triggered<total
    print(f'HES ARM64 120 Hz pressure, 60 Hz fallback, backlog and matching waits: {total} frames, {triggered} renewals OK')
if '_hes_gpu_frame_stamp' in s or os.getenv('HES_FRAME_VOTE')=='1':
    frame_vote()

# Stub only ICC_IAR1, ICC_EOIR1 and the external registered handlers.
# Exercise the real route lookup, threshold, level checks, writes and atomics.
irq=s['__ZN6ArmCpu9interruptEv']
size=min(v for v in s.values() if v>irq)-irq
def intercept(m,at,n,op):
    global ack,active,dispatch
    if op&~31==0xd538cc00:
        assert active is None
        active=source if ack<count else None
        m.reg_write(X+(op&31),active if active is not None else 1023)
    elif op&~31==0xd518cc20:
        assert active==m.reg_read(X+(op&31)) and dispatch==ack+1
        active=None
        ack+=1
    else:
        assert active==source and ack==dispatch
        if source>=8192:assert (m.reg_read(X),m.reg_read(X+1))==(source&1,0)
        dispatch+=1
    m.reg_write(PC,at+4)
for j,(op,) in enumerate(struct.iter_unpack('<I',kc.read(irq|high,size))):
    if op&~31 in (0xd538cc00,0xd518cc20) or op&~1023==0xd73f0800:
        pc=irq+j*4
        cpu.hook_add(UC_HOOK_CODE,intercept,op,pc,pc)
def gic(m,kind,at,n,x,_):
    assert active is None and n==4 and ack==16384
    events.append((at-dist,x if kind==UC_MEM_WRITE else None))
cpu.hook_add(UC_HOOK_MEM_READ|UC_HOOK_MEM_WRITE,gic,begin=dist,end=dist+4095)
put(s['__ZL5gDist'],dist,8)
put(s['__ZL14gHesLpiHandler'],1,8)
counters=s['_hes_irq_drain']
spi=297
put(s['__ZL10gSpiRoutes']+spi*4,1)
trigger=0xc00+4*(spi//16)
word=4*(spi//32)
bit=1<<(spi%32)
reads=[(x,None) for x in (trigger,0x100+word,0x200+word)]
cases=[
    (spi,128,0,bit,bit,[]),(spi,16383,0,bit,bit,[]),
    (spi,16384,2<<(2*(spi%16)),bit,bit,reads[:1]),
    (spi,16384,0,0,bit,reads[:2]),(spi,16384,0,bit,0,reads),
    (spi,16384,0,bit,0xffffffff,reads),
    (spi,16384,0,bit|1,bit,reads+[(0x180+word,bit)]),
    (8192,129,0,0,0,[]),(8193,200001,0,0,0,[])]
for source,count,mode,enabled,pending,expected in cases:
    events=[]
    ack=dispatch=0
    active=None
    put(trigger+dist,mode)
    put(dist+0x100+word,enabled)
    put(dist+0x200+word,pending)
    put(counters,0,24)
    run(irq,obj,limit=256*(count+1))
    taken=min(200000,count)
    assert active is None and ack==dispatch==taken and events==expected,(source,ack,events)
    masked=len(events)==4
    observed=struct.unpack('<6I',cpu.mem_read(counters,24))
    assert observed==(masked,source if masked else 0,count>taken,source if count>taken else 0,
                      taken>128,taken if taken>128 else 0),observed
print('HES ARM64 SPI 297, level/edge, LPIs 8192/8193, EOI and 200000 IRQ bound OK')
