"""Run compiled panic routine with synthetic counter, IMEM and trapped SMC."""
from pathlib import Path
import subprocess, re, struct
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_WRITE
from unicorn.arm64_const import UC_ARM64_REG_PC, UC_ARM64_REG_X0

kernel, = Path('upstream/out/hes').glob('*/*/tree/build/xnu/ios-obj/*/mach*.unstripped.noctf')
asm = subprocess.check_output(['llvm-objdump','--disassemble-symbols=_hes_panic_fastboot',kernel],text=True)
rows = re.findall(r'^[a-f0-9]+:\s+([a-f0-9]{8})\s+([^\n]+)',asm,re.M)
code = b''.join(struct.pack('<I',int(word,16)) for word,_ in rows)
assert len(code) and sum('CNTVCT_EL0' in op for _,op in rows)==2
assert sum(op.startswith('smc') for _,op in rows)==1
import sys
if len(sys.argv)>1:
    blob=Path(sys.argv[1]).read_bytes()
    # Prelink relocates the page immediate of the IMEM pointer's ADRP.
    assert blob.count(code[:36])==1
    pos=blob.index(code[:36])
    final=blob[pos:pos+len(code)]
    for n,(_,op) in enumerate(rows):
        delta=struct.unpack_from('<I',final,4*n)[0]^struct.unpack_from('<I',code,4*n)[0]
        assert not delta or (op.startswith('adrp') and not delta & 0x9f00001f)
    code=final
def run(freq, mapped):
    u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    u.mem_map(0x10000,4096)
    u.mem_map(0x20000,4096)
    u.mem_write(0x10000,code)
    ticks=[91,91+30*freq-1,91+30*freq]
    events=[]
    def hook(uc,pc,size,data):
        op=rows[(pc-0x10000)//4][1]
        if op.startswith(('mrs','ldr')):
            reg=UC_ARM64_REG_X0+int(re.search(r'x(\d+)',op)[1])
            value=(0x2065c if mapped else 0) if op.startswith('ldr') else (freq if 'CNTFRQ' in op else ticks.pop(0))
            uc.reg_write(reg,value)
            uc.reg_write(UC_ARM64_REG_PC,pc+4)
        elif op.startswith(('smc','ret')):
            events.append((op.split()[0],uc.reg_read(UC_ARM64_REG_X0)))
            uc.emu_stop()
    def write(uc,access,addr,size,value,data):
        assert not ticks and (addr,size,value)==(0x2065c,4,0x77665500)
        events.append('marker')
    u.hook_add(UC_HOOK_CODE,hook)
    u.hook_add(UC_HOOK_MEM_WRITE,write)
    u.emu_start(0x10000,0x10000+len(code),count=150)
    if freq and mapped:
        assert events==['marker',('smc',0x84000009)],events
    else:
        assert len(events)==1 and events[0][0]=='ret',events
for args in [(19200000,True),(100000000,True),(0,True),(19200000,False)]:
    run(*args)
print('D48 ARM64 timer boundary, IMEM marker, PSCI and fallback checks OK')
