"""Exercise the released CPU idle branch, secondary table clean and Mach clock conversion."""
from pathlib import Path
import re, struct, subprocess, sys
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_UNMAPPED
from unicorn.arm64_const import (UC_ARM64_REG_PC as PC, UC_ARM64_REG_LR as LR, UC_ARM64_REG_SP as SP,
                                UC_ARM64_REG_X0 as X, UC_CPU_ARM64_MAX)
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'upstream/kits/XnuPrelink'))
from kc_image import Image
from hes_macho_pages import page_data
if not __debug__:raise SystemExit('requires assertions')
p=Path(sys.argv[1])
image=Image(p.read_bytes())
nm=subprocess.check_output(['xcrun','nm',p],text=True)
mask=(1<<44)-1
syms={n:int(a,16) for a,n in re.findall(r'(?m)^([0-9a-f]+) [SsTtDdBb] _(\w+)$',nm)}
high=syms['cpu_idle'] & ~mask
addr={n:v & mask for n,v in syms.items() if v & ~mask==high}
uc=Uc(UC_ARCH_ARM64,UC_MODE_ARM);uc.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
mapped=set()
def page(at):
    lo=at&~4095
    if lo not in mapped:
        raw=page_data(image,high|lo)
        assert len(raw)==4096
        uc.mem_map(lo,4096);uc.mem_write(lo,raw);mapped.add(lo)
def fault(cpu,kind,at,*unused):
    page(at)
    return True
uc.hook_add(UC_HOOK_MEM_UNMAPPED,fault)
def store(name,val):
    page(addr[name]);uc.mem_write(addr[name],struct.pack('<I',val))
def word(at):return int.from_bytes(image.read(high|at,4),'little')
def signed(i,bits):return i-(1<<bits) if i>>(bits-1) else i
def calls(name,target,n):
    for at in range(addr[name],addr[name]+n,4):
        inst=word(at)
        if inst>>26==0x25 and at+4*signed(inst&0x3ffffff,26)==addr[target]:
            yield at
# Run only the WFI gate, terminating at the actual barrier/WFI. Hook the
# platform flush and simulated-wait entry so the host never executes them.
idle,=calls('cpu_idle','platform_cache_idle_enter',0x320)
c4='hes_c4_idle' in addr
barrier,=[a for a in range(idle,idle+(112 if c4 else 48),4)
          if word(a)==0xd5033f9f and word(a+4)==0xd503207f]
if c4:
    attempt,=calls('cpu_idle','hes_c4_idle',0x320)
    assert attempt+8==barrier and word(attempt-4)&0xffc0001f==0x79400000
    local=0x30100000
    uc.mem_map(local,4096)
    uc.mem_write(local,struct.pack('<H',6))
    cpu_reg=word(attempt-4)>>5&31
    assert cpu_reg<29 and (word(attempt-4)>>10&4095)==0
    uc.reg_write(X+cpu_reg,local)
    handled=False
starts=[]
for a in range(idle-96,idle,4):
    ldr,cbz=word(a),word(a+4)
    if ldr&0xffc00000!=0xb9400000 or cbz>>24!=0x34 or (ldr&31)!=(cbz&31):continue
    offset=((ldr>>10)&4095)*4
    end=a+4+4*signed((cbz>>5)&0x7ffff,19)
    if offset==(addr['wfi']&4095) and end>barrier:
        starts.append((a,(ldr>>5)&31,end))
(start,reg,exit_pc),=starts
assert reg<29
def step(cpu,pc,size,ignored):
    if pc in (barrier,exit_pc) or (c4 and pc==barrier+8):
        observed.append('wait' if pc==barrier else 'retained' if pc==barrier+8 else 'skip')
        cpu.emu_stop()
    elif word(pc)>>26==0x25:
        if pc==idle:observed.append('flush')
        elif c4 and pc==attempt:
            assert cpu.reg_read(X)==6
            observed.append('retention')
            cpu.reg_write(X,int(handled))
        else:
            assert word(pc+4)==0xd5033f9f
            observed.append('simulate')
        cpu.reg_write(PC,pc+4)
hook=uc.hook_add(UC_HOOK_CODE,step)
observed=[]
for count in (1,2,8):
    for enabled in (0,1,2):
        for mode in (0,1,2):
            store('real_ncpus',count);store('hes_idle_smp',enabled);store('wfi',mode)
            uc.reg_write(X+reg,addr['wfi']&~4095)
            observed.clear()
            uc.emu_start(start,0,count=48)
            expected=['skip'] if not mode else (['flush','simulate','wait'] if mode==2 else
                     (['wait'] if count>1 and enabled==1 else ['flush','wait']))
            if c4 and (count,enabled,mode)==(8,1,1):expected=['retention','wait']
            assert observed==expected,(count,enabled,mode,observed)
if c4:
    store('real_ncpus',8);store('hes_idle_smp',1);store('wfi',1)
    uc.reg_write(X+reg,addr['wfi']&~4095)
    handled=True
    observed.clear()
    uc.emu_start(start,0,count=48)
    assert observed==['retention','retained'],observed
    print('HES linked C4 gate, CPU index, WFI fallback and single wait per idle OK')
uc.hook_del(hook)
if c4:
    # Execute the actual linked code with only system register reads,
    # the quiesce query and the call to the secure monitor stubbed out.
    regs={0xd53be320:1,0xd53be340:120000,0xd53b4220:128,0xd538cce0:1,
          0xd5384600:255,0xd538cc40:1023,0xd53be040:100000}
    enable='_ZN5hesc4L7enabledE'
    delivered='_ZN5hesc4L9deliveredE'
    error='_ZN5hesc4L5errorE'
    freq=addr['_ZN5hesc4L9thresholdE']
    record=addr['_ZN5hesc4L6countsE']
    store(enable,1);store(delivered,255);store(error,0)
    store('_ZL15gCoreOnlineMask',255);store('mp_kdp_trap',0)
    page(freq);page(record);page(record+1023)
    uc.mem_write(freq,struct.pack('<QQ',10752,13172))
    uc.mem_write(record,bytes(1024))
    monitor=[]; quiescing=rc=0
    def emulate(cpu,pc,n,unused):
        op=word(pc)
        if op&~31 in regs:cpu.reg_write(X+(op&31),regs[op&~31])
        elif op==0xd4000003:
            args=tuple(cpu.reg_read(X+i) for i in range(4))
            assert args==(0xc4000001,4,0,0),args
            monitor.append(args)
            cpu.reg_write(X,rc&0xffffffff)
        elif op>>26==0x25:
            assert pc+4*signed(op&0x3ffffff,26)==addr['ml_is_quiescing']
            cpu.reg_write(X,quiescing)
        else:return
        cpu.reg_write(PC,pc+4)
    hook=uc.hook_add(UC_HOOK_CODE,emulate)
    def enter(idx,want):
        monitor.clear()
        uc.reg_write(SP,local+4096);uc.reg_write(LR,local);uc.reg_write(X,idx)
        uc.emu_start(addr['hes_c4_idle'],local,count=130)
        assert uc.reg_read(PC)==local and uc.reg_read(SP)==local+4096
        assert len(monitor)==uc.reg_read(X)==want,(idx,want,monitor,uc.reg_read(X))
    for i in range(9):enter(i,int(1<=i<=7))
    for key,bad in [(enable,0),(delivered,0xbf),('_ZL15gCoreOnlineMask',0xfe),
                    ('mp_kdp_trap',1),(error,1)]:
        saved=bytes(uc.mem_read(addr[key],4));store(key,bad);enter(6,0);uc.mem_write(addr[key],saved)
    quiescing=1;enter(6,0);quiescing=0
    for key,bad in [(0xd53be320,0),(0xd53be320,3),(0xd53be320,5),(0xd53b4220,0),
                    (0xd538cce0,0),(0xd5384600,128),(0xd538cc40,1),(0xd538cc40,27),
                    (0xd53be340,2**64-1),(0xd53be340,100000),(0xd53be340,99999)]:
        saved=regs[key];regs[key]=bad;enter(6,0);regs[key]=saved
    for idx,minimum in [(1,10752),(5,10752),(6,13172),(7,13172)]:
        regs[0xd53be340]=99999+minimum;enter(idx,0)
        regs[0xd53be340]+=1;enter(idx,1)
    rc=-3;enter(7,1);enter(7,0)
    assert not int.from_bytes(uc.mem_read(addr[enable],4),'little')
    assert int.from_bytes(uc.mem_read(addr[error],4),'little',signed=True)==rc
    assert struct.unpack('<QQ',uc.mem_read(record+7*128,16))==(3,2)
    uc.hook_del(hook)
    print('HES C4 SGI masks, IRQ vetoes, both timing boundaries, PSCI state 4 and refusal fallback OK')
# Check the argument preparation for the final cache operation itself.
clean=list(calls('cpu_start','flush_dcache',0x148))
assert len(clean)==3
at=clean[-1]
assert word(at-16)&0x9f00001f==0x90000000
uc.emu_start(at-16,at,count=8)
assert [uc.reg_read(X+i) for i in range(3)]==[addr['cpu_ttep'],8,0]
base=0x30000000;uc.mem_map(base,8192)
tests=0
for hz in (19200000,24000000,100000000):
    store('RTClockData',hz)
    for second in (0,1,86400,100000000):
        for rest in (0,1,18,19,20,23,24,hz//3,hz//2,hz-2,hz-1):
            ticks=second*hz+rest
            uc.mem_write(base,b'\xff'*16)
            uc.reg_write(X,ticks);uc.reg_write(X+1,base);uc.reg_write(X+2,base+8)
            uc.reg_write(LR,base+4096)
            uc.emu_start(addr['absolutetime_to_microtime'],base+4096,count=64)
            sec,usec,guard=struct.unpack('<QII',uc.mem_read(base,16))
            assert (sec,usec,guard)==(second,rest*1000000//hz,0xffffffff)
            tests+=1
print('HES ARM64 Oryon idle 27 branches, DSB/WFI, secondary TTBR clean and',tests,'clock boundaries OK')
