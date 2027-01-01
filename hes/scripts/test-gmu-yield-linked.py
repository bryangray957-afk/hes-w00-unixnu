"""Exercise the HES arm64e wait slice under a mocked kernel clock and sleep primitive."""
from pathlib import Path
import re
import subprocess
import sys

from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm64_const import (UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_X2,
                                 UC_ARM64_REG_X3, UC_ARM64_REG_SP, UC_ARM64_REG_LR,
                                 UC_ARM64_REG_PC, UC_CPU_ARM64_MAX)

if not __debug__:
    raise SystemExit('requires assertions')
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'upstream/kits/XnuPrelink'))
from kc_image import Image

path=Path(sys.argv[1])
kernel=Image(path.read_bytes())
listing=subprocess.check_output(['xcrun','nm','-n',path],text=True)
symbols={s:int(a,16) for a,s in re.findall(r'(?m)^([0-9a-f]+) [SsTtBbDd] (\S+)$',listing)}
mask=(1<<44)-1
pc=symbols['_hes_gmu_yield_locked']
code=kernel.read(pc,min(a for a in symbols.values() if a>pc)-pc)
pc&=mask
g,completion,pending,clock,interval,sleep=[symbols[x]&mask for x in (
    '__ZN12_GLOBAL__N_11gE','__ZN12_GLOBAL__N_113hesCompletionE','_hesGmuPending',
    '_mach_absolute_time','_clock_interval_to_deadline','_IOLockSleepDeadline')]
w,stack,stop=0x1f1000,0x1f2000,0x1f3000
tests=0

def run(us,limit,expected,*,published=True,retiring=False,worker=True,active=True,timeout=False,late=False):
    global tests
    m=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    m.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
    for page in {a&~4095 for a in (pc,pc+len(code),g,g+191,completion,w,stack,stop,pending,clock,interval,sleep)}:
        m.mem_map(page,4096)
    m.mem_write(pc,code)
    def put(a,x,n=8):m.mem_write(a,int(x).to_bytes(n,'little'))
    def get(a,n=8):return int.from_bytes(m.mem_read(a,n),'little')
    # Published::published, lock, retire_in_flight. Validate the real field
    # offsets as well as the completion event identity at the call boundary.
    put(g,published,1);put(g+72,0x9800);put(g+186,retiring,1)
    put(completion,worker)
    put(w,100);put(w+8,limit);put(w+16,1,1)
    for n,old in enumerate((5,2,1,15)):put(w+24+n*8,old)
    calls=[]
    ticks=[300,270 if late else 499]
    def model(m,addr,size,data):
        calls.append(addr)
        x0,x1,x2,x3=[m.reg_read(r) for r in (UC_ARM64_REG_X0,UC_ARM64_REG_X1,
                                             UC_ARM64_REG_X2,UC_ARM64_REG_X3)]
        if addr==pending:m.reg_write(UC_ARM64_REG_X0,int(active))
        if addr==clock:m.reg_write(UC_ARM64_REG_X0,ticks.pop(0))
        if addr==interval:
            assert x0==expected and x1==1000 and stack<=x2<stack+4096
            put(x2,1732+24*expected)
        if addr==sleep:
            assert (x0,x1,x2,x3)==(0x9800,completion,1732+24*expected,0)
            assert 0<expected<=125 and us+expected+20<=limit
            m.reg_write(UC_ARM64_REG_X0,int(timeout))
    for a in (pending,clock,interval,sleep):
        put(a,0xd65f03c0,4)
        m.hook_add(UC_HOOK_CODE,model,begin=a,end=a)
    m.reg_write(UC_ARM64_REG_X0,w)
    m.reg_write(UC_ARM64_REG_X1,100+us)
    m.reg_write(UC_ARM64_REG_SP,stack+4096)
    m.reg_write(UC_ARM64_REG_LR,stop)
    m.emu_start(pc,stop,count=200)
    assert m.reg_read(UC_ARM64_REG_PC)==stop
    wanted=[pending] if worker and published and not retiring else []
    if expected:wanted+=[interval,clock,sleep,clock]
    assert calls==wanted
    assert get(w,8)==100 and get(w+8)==limit and get(w+17,1)==bool(expected)
    assert get(w+24)==6 and get(w+32)==2+bool(expected)
    assert get(w+40)==1+bool(expected and timeout)
    assert get(w+48)==15+(199 if expected and not late else 0)
    tests+=1

for us in [-1,0,1,39,40,41,1999,2000,2001,8000]:
    for remaining in [-1,0,1,20,40,41,63,64,65,84,85,125,145,146,99999]:
        limit=max(0,us+remaining)
        expected=min(64 if us<2000 else 125,remaining-20) if us>=40 and remaining>40 else 0
        run(us,limit,expected,timeout=bool(remaining%2))
run(2100,10000,0,worker=False)
run(2100,10000,0,active=False)
run(2100,10000,0,published=False)
run(2100,10000,0,retiring=True)
run(2100,10000,125,late=True)
run(2100,2**64-1,125,timeout=True)
print('HES ARM64 WindowServer WaitFence',tests,'deadline, wake, retirement and worker checks OK')
