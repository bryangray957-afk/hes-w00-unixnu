"""Run the HES ARM64 CQ wait against a simulated timer, scheduler and completion IRQ."""
from pathlib import Path
import re
import struct
import subprocess
import sys

from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_UNMAPPED
from unicorn.arm64_const import (UC_ARM64_REG_X0 as X, UC_ARM64_REG_LR as LR, UC_ARM64_REG_PC as PC,
                                 UC_ARM64_REG_SP as SP, UC_CPU_ARM64_MAX)

sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'upstream/kits/XnuPrelink'))
from kc_image import Image
if not __debug__:raise SystemExit('requires assertions')

path=Path(sys.argv[1])
kc=Image(path.read_bytes())
nm=subprocess.check_output(['xcrun','nm','-n',path],text=True)
mask=(1<<44)-1
syms={name:int(a,16) for a,name in re.findall(r'(?m)^([0-9a-f]+) [SsTt] (\S+)$',nm)}
high=syms['_hesWideClient']&~mask
syms={n:v&mask for n,v in syms.items() if v&~mask==high}
wait=syms['__ZN7CanoeIO4waitEjbj']
pause=syms['__ZN7CanoeIO7cqPauseEjb']
lane=syms['__ZN13CanoeDispatch4Lane7executeEv']
def body(start):
    size=min(v for v in syms.values() if v>start)-start
    return {start+i*4:v for i,(v,) in enumerate(struct.iter_unpack('<I',kc.read(start|high,size)))}
for entry in (wait,lane):
    calls={pc+4*((op&0x3ffffff)-(0x4000000 if op&0x2000000 else 0))
           for pc,op in body(entry).items() if op>>26==0x25}
    assert {syms['_preemption_enabled'],syms['_ast_pending'],syms['_IOLockSleepDeadline'],pause}<=calls

uc=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
uc.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
def page(m,access,address,size,value,unused):
    base=address&~4095
    assert base>=0x100000000,hex(address)
    m.mem_map(base,4096)
    m.mem_write(base,kc.read(high|base,4096))
    return True
uc.hook_add(UC_HOOK_MEM_UNMAPPED,page)
obj,guard,ast,done,stack=0x4000000,0x4000500,0x4000600,0x4001000,0x4003000
uc.mem_map(obj,stack-obj)
# With persistent Data, the last member of CanoeMcq is the shared
# 64-bit gate pointer. CanoeIO still starts at obj, every field after
# the MCQ moves by exactly one pointer.
fields=obj+(8 if '_hesDataPrepare' in syms else 0)
def put(addr,x,n=4):uc.mem_write(addr,int(x).to_bytes(n,'little'))
def get(addr,n=4):return int.from_bytes(uc.mem_read(addr,n),'little')
def stub(m,address,size,name):
    global held,clockCalls
    a,b,c,d=[m.reg_read(X+j) for j in range(4)]
    events.append(name)
    if name=='_preemption_enabled':m.reg_write(X,int(block))
    elif name=='_ast_pending':
        assert block and not held
        m.reg_write(X,ast)
    elif name=='_IODelay':
        assert not held
        delays.append(a)
    elif name=='_clock_interval_to_deadline':
        assert not held and block and b==1000 and stack-128<c<stack
        deadlines.append(a)
        put(c,50000+24*a,8)
    elif name=='_lck_mtx_lock':
        assert a==guard and not held and block
        held=True
    elif name=='_lck_mtx_unlock':
        assert a==guard and held
        held=False
    elif name=='_IOLockSleepDeadline':
        assert held and (a,b,c,d)==(guard,fields+212,50000+24*deadlines[-1],0)
        put(b,get(b)+1)
        m.reg_write(X,0)
    elif name=='_IOSleep':
        assert block and not held and a==1
        delays.append(1000)
    else:raise AssertionError(name)
    m.reg_write(PC,m.reg_read(LR))
for name in ('_preemption_enabled','_ast_pending','_IODelay','_clock_interval_to_deadline',
             '_lck_mtx_lock','_lck_mtx_unlock','_IOLockSleepDeadline','_IOSleep'):
    pc=syms[name]
    uc.hook_add(UC_HOOK_CODE,stub,name,begin=pc,end=pc)
def counter(m,address,size,reg):
    global clockCalls
    m.reg_write(X+reg,100+(0 if stopped else clockCalls))
    clockCalls+=1
    m.reg_write(PC,address+4)
regs={pc:op&31 for pc,op in body(pause).items() if op&~31==0xd53be040}
assert len(regs)>=2
for pc,r in regs.items():uc.hook_add(UC_HOOK_CODE,counter,r,begin=pc,end=pc)

def run(attempt,depth,flags,pending,hz=19200000,freeze=False):
    global clockCalls,events,held,deadlines,delays,block,stopped
    clockCalls=0
    events=[];deadlines=[];delays=[]
    held=False;stopped=freeze
    block,signal,routed,poll,finished=[bool(flags&(1<<n)) for n in range(5)]
    irq=routed and not poll
    uc.mem_write(obj,bytes(512))
    put(fields+172,hz);put(fields+212,int(finished))
    put(fields+264,guard if signal else 0,8);put(fields+297,routed,1)
    put(ast,pending)
    uc.reg_write(SP,stack);uc.reg_write(LR,done)
    for n,x in enumerate((obj,attempt,int(poll),depth)):uc.reg_write(X+n,x)
    uc.emu_start(wait,done,count=6000)
    assert not held and uc.reg_read(PC)==done and uc.reg_read(SP)==stack
    shallow=irq and depth<6 and attempt<2 and signal and block
    fast=shallow and not (pending&7)
    assert events.count('_ast_pending')==int(shallow) and events.count('_preemption_enabled')==1
    if irq and depth>=6:us=44
    elif attempt<4:us=1
    elif not irq and attempt<32:us=4
    elif attempt<64:us=44
    else:us=1000
    if not block:us=min(us,4)
    elif signal and irq and not fast and us<44:us=44
    sleep=us>=44 and signal and block
    assert deadlines==([us] if sleep else [])
    assert events.count('_IOLockSleepDeadline')==int(sleep and not finished)
    assert int(sleep and not finished and irq)==get(fields+160)
    assert get(fields+148)==int(not sleep)
    assert get(fields+152)==int(sleep and us==44)
    assert get(fields+156)==int(sleep and us==1000)
    raw=fast and hz==19200000 and not freeze
    assert delays==([] if sleep or raw else [us])
    if raw:assert clockCalls==21 and get(fields+192,8)==20
    if freeze:assert clockCalls==514
    assert get(fields+188)==int(fast and hz and not raw)
count=0
for f in range(32):
    for stage in (0,1,2,3,4,31,32,64):
        for depth in (1,5,6,16):
            for bits in (0,1,2,4,8):
                run(stage,depth,f,bits)
                count+=1
run(0,1,7,0,24000000)
run(1,1,7,0,19200000,True)
run(0,1,7,0,0)
print(f'HES ARM64 UFS CQ {count+3} IRQ, AST, depth, timer and lost-clock checks OK')
