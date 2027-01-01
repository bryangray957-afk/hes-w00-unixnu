"""Replay the installed AArch64 guard and inspect actual display call sites."""
from pathlib import Path
import re
import struct
import subprocess
import sys
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm64_const import UC_ARM64_REG_X0, UC_ARM64_REG_LR, UC_ARM64_REG_PC, UC_ARM64_REG_SP, UC_CPU_ARM64_MAX

if not __debug__:
    raise SystemExit('requires assertions')
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'upstream/kits/XnuPrelink'))
from kc_image import Image

kernel=Path(sys.argv[1])
binary=kernel.read_bytes()
img=Image(binary)
listing=subprocess.check_output(['xcrun','nm','-n',kernel],text=True)
syms={s:int(a,16) for a,s in re.findall(r'(?m)^([0-9a-f]+) [SsTtBbDd] (\S+)$',listing)}
addrs=sorted(set(syms.values()))
mask=(1<<44)-1


def calls(fn,callee):
    a=syms[fn]
    b=addrs[addrs.index(a)+1]
    code=img.read(a,b-a)
    return [a+i for i in range(0,len(code),4)
            if struct.unpack_from('<I',code,i)[0]==(0x94000000|(((syms[callee]-a-i)//4)&0x3ffffff))]


kick='__ZN19NativeLegacyDisplay8kickOnceEv'
entry='__ZN15HesScanoutGuard5claimEjPKyjjjjPKjPv'
convert='__ZL15convertHalfRowsPVvyyPKvyyjjjb'
assert calls(kick,'_hes_dpu_borrow') and calls(kick,'_hes_sync_fp16') and calls(kick,convert)
assert calls('_hes_dpu_borrow','_hes_scanout_claim')
assert calls('_hes_scanout_claim',entry)
assert not calls('_hes_dpu_borrow','_hes_sync_fp16') and not calls('_hes_dpu_borrow',convert)
service='__ZN19NativeLegacyDisplay15hesServiceLeaseEv'
assert calls(service,'_hes_dpu_evict') and calls(service,convert) and calls(service,'_hes_dpu_commit')
assert calls('__ZN19NativeLegacyDisplay11hesPollFlipEv','_hes_dpu_borrowed_latched')
if '_hes_gpu_copy' in syms or '_hes_dpu_gpu_copy' in syms:
    # The v13 desktop has two hardware paths and a separate mode-2 boot
    # option. The mode-3 copy must go through the real A840 driver.
    blit='_hes_dpu_gpu_copy'
    assert calls(kick,blit) and calls(service,blit)
    assert calls(blit,'_hes_gpu_copy')
    assert calls('__ZN19NativeLegacyDisplay11hesPollFlipEv','_hes_dpu_gpu_latched')
    assert not calls(blit,convert) and not calls(blit,'_hes_sync_fp16')
    print('HES Adreno A2D private scanout and writer evacuation linked')
for hook in ('_hes_dpu_bgra','_hes_dpu_rgba16'):
    assert img.read(syms[hook],12)==bytes.fromhex('5f2403d500008052c0035fd6')

# XNU has localized the C++ method and specialized its implicit this pointer
# to the single global guard. Verify that ABI before setting test registers.
pc=syms[entry]
code=img.read(pc,addrs[addrs.index(pc)+1]-pc)
matches='__ZNK15HesScanoutGuard6Buffer7matchesEPKyj'
dual=matches in syms and bool(calls(entry,matches))
if dual:
    # In the dual-format image the outer function checks slot before any
    # page access. The specialized inner method uses w0 as that checked
    # index and calls Buffer::matches, with all arguments in x0..x7.
    assert len(calls(entry,matches))==1 and len(calls('_hes_scanout_claim',entry))==1
    assert struct.pack('<I',0xf8605908) in code[:80] # ldr x8,[x8,w0,uxtw #3]
else:
    assert img.read(pc+0x18,4)==struct.pack('<I',0x7100041f)
base=syms['_hesScanout']&mask
count=6480
index=count*4
meta=index+16384*4+4096  # Buffer::occupied groups, also checked by the C++ layout test
slot_bytes=meta+32
leases=3 if b'MARK DPU ROTATE ' in binary else 2
live=slot_bytes*(leases+1)
proof=live+8*(leases+1)
cookie=proof+32
state_bytes=cookie+8-live
key=meta+16


def check_source_overlap():
    """Only a missing GPU writer can move a private-slot wait past the source sync."""
    func='_hes_scanout_no_writer'
    assert calls('_hes_dpu_borrow',func)
    assert not calls(func,'_hesGmuProgress')
    address=syms[func]
    body=img.read(address,addrs[addrs.index(address)+1]-address)
    g,attempt,unlock,pending=(syms[k]&mask for k in
        ('__ZN12_GLOBAL__N_11gE','_IOLockTryLock','_IOLockUnlock','_hesGmuPending'))
    stack,stop=0x230000,0x230ff0
    cpu=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
    for page in {v&~4095 for v in (address&mask,(address&mask)+len(body),stack,g,g+191,
                                   base+live,base+cookie+7,attempt,unlock,pending)}:
        cpu.mem_map(page,4096)
    cpu.mem_write(address&mask,body)
    def put(where,value,width=8):
        cpu.mem_write(where,value.to_bytes(width,'little'))
    def model(m,at,n,user):
        order.append(at)
        if at in (attempt,unlock):assert m.reg_read(UC_ARM64_REG_X0)==0x9800
        if at==attempt:
            if case=='unpublished':put(g,0,1)
            m.reg_write(UC_ARM64_REG_X0,int(case!='busy'))
        if at==pending:m.reg_write(UC_ARM64_REG_X0,int(case=='pending'))
        m.reg_write(UC_ARM64_REG_PC,m.reg_read(UC_ARM64_REG_LR))
    for at in (attempt,unlock,pending):cpu.hook_add(UC_HOOK_CODE,model,None,at,at)
    bindings=['front','old','next'][:leases]+['draft','proof']
    cases=['ok','cold','lock','busy','unpublished','submit','wake','retiring','pending']+bindings
    checks=0
    for case in cases:
        for reason in range(9):
            order=[]
            put(g,int(case!='cold'),1)
            put(g+16,0 if case=='submit' else 1)
            put(g+72,0 if case=='lock' else 0x9800)
            put(g+160,0 if case=='wake' else 1)
            put(g+186,int(case=='retiring'),1)
            for k,name in enumerate(bindings):
                put(base+live+8*k,int(case==name))
            put(base+proof+24,reason,4)
            before=cpu.mem_read(base+live,state_bytes)
            cpu.reg_write(UC_ARM64_REG_SP,stack+4096)
            cpu.reg_write(UC_ARM64_REG_LR,stop)
            cpu.emu_start(address&mask,stop,count=128)
            assert cpu.reg_read(UC_ARM64_REG_PC)==stop
            assert cpu.reg_read(UC_ARM64_REG_X0)==int(case=='ok' and reason<=1),(case,reason)
            assert before==cpu.mem_read(base+live,state_bytes)
            expected=[] if case in ('cold','lock') else [attempt]
            if expected and case!='busy':
                if case not in ('unpublished','submit','wake','retiring'):expected.append(pending)
                expected.append(unlock)
            assert order==expected,(case,reason,order)
            checks+=1
    print('HES ARM64 no-writer snapshot, busy, pending, retirement, leases and reset OK',checks,'cases')


if '_hes_scanout_no_writer' in syms and '_hesGmuPending' in syms:
    check_source_overlap()
pt,done,stop=0x18000000,0x18010000,0x18020000
if dual:
    # Exercise the real bounds guard with no mappings for the page table,
    # output, global driver state or locks. An unchecked slot will fault.
    wrapper=syms['_hes_scanout_claim']
    outer=img.read(wrapper,addrs[addrs.index(wrapper)+1]-wrapper)
    for bad in (leases,leases+1,0xffffffff):
        m=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
        m.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
        m.mem_map((wrapper&mask)&~4095,8192)
        m.mem_write(wrapper&mask,outer)
        m.mem_map(stop-4096,8192)
        m.reg_write(UC_ARM64_REG_SP,stop)
        m.reg_write(UC_ARM64_REG_LR,stop)
        for i,v in enumerate((bad,pt,count,0x500,done)):
            m.reg_write(UC_ARM64_REG_X0+i,v)
        m.emu_start(wrapper&mask,stop,count=100)
        assert m.reg_read(UC_ARM64_REG_PC)==stop and m.reg_read(UC_ARM64_REG_X0)==3
pages=[0x842000+i*3 for i in range(count)]
leaves=[(p<<12)|0x60000000000ec3 for p in pages]


def run(*,slot=0,candidate=True,busy=False,alias=None,change=None,epoch=9,last=220,tail=0,
        completed=220,ring_done=220,length=count,other_timer=False,expired=False,certified=count):
    cpu=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
    def region(address,n):
        cpu.mem_map(address&~4095,((address&4095)+n+4095)&~4095)
    region(pc&mask,len(code))
    region(base,live+state_bytes)
    region(pt,0x21000)
    if dual:
        func=syms[matches]
        body=img.read(func,addrs[addrs.index(func)+1]-func)
        region(func&mask,len(body))
        cpu.mem_write(func&mask,body)
        cpu.reg_write(UC_ARM64_REG_SP,stop)
    cpu.mem_write(pc&mask,code)
    def put(a,v):
        cpu.mem_write(a,struct.pack('<Q',v))
    def read(a):
        return struct.unpack('<Q',cpu.mem_read(a,8))[0]
    cpu.mem_write(base,struct.pack(f'<{count}I',*pages))
    cpu.mem_write(base+meta,struct.pack('<III',220,1,9))
    if dual:cpu.mem_write(base+meta+12,struct.pack('<I',certified))
    if tail:cpu.mem_write(base+meta+27,bytes([tail]))
    if candidate:put(base+proof,base)
    if busy:put(base+live+slot*8,base+slot_bytes)
    if other_timer:put(base+cookie,0x300)
    if expired:put(base+proof+8,(1<<63)-1)
    if alias is not None:
        other=base+slot_bytes
        put(base+live+8,other)
        p=pages[alias]
        bucket=((p*2654435761)&0xffffffff)>>18
        cpu.mem_write(other+index+bucket*4,struct.pack('<I',p))
    want=leaves.copy()
    if change is not None:want[change]^=1<<12
    cpu.mem_write(pt,struct.pack(f'<{count}Q',*want))
    cpu.mem_write(done,struct.pack('<II',0,ring_done))
    for i,v in enumerate([slot,pt,length,epoch,last,completed,done,0x500]):
        cpu.reg_write(UC_ARM64_REG_X0+i,v)
    cpu.reg_write(UC_ARM64_REG_LR,stop)
    cpu.emu_start(pc&mask,stop,count=2000000)
    assert cpu.reg_read(UC_ARM64_REG_PC)==stop
    rc=cpu.reg_read(UC_ARM64_REG_X0)&0xffffffff
    if not rc:
        assert read(base+live+slot*8)==base and read(base+key)==(1<<63)|1
        assert not read(base+proof) and read(base+cookie)==0x500
    else:
        assert not read(base+key) and read(base+proof)==(base if candidate else 0)
    return rc


checks=[({},0),({'slot':1},0),({'expired':True},0),({'slot':leases},6),({'candidate':False},1),
        ({'busy':True},6),({'other_timer':True},6),({'length':count-1},3),({'epoch':10},5),
        ({'last':229,'completed':229},5),({'completed':219},4),({'ring_done':219},4)]
for i in (0,1097,count//2,count-1):
    checks.extend([({'alias':i},6),({'change':i},3)])
if b'MARK DPU TAIL direct' in binary:
    checks.extend([({'last':221},4),({'last':221,'tail':1},0),
                   ({'last':221,'tail':1,'completed':219},4),
                   ({'last':221,'tail':1,'ring_done':219},4),
                   ({'last':221,'tail':1,'change':1337},3),
                   ({'last':221,'tail':1,'alias':1337},6),
                   ({'last':222,'tail':1},4),({'last':228,'tail':8},0)])
if dual:
    # The caller's rejection is exercised above. Never bypass the wrapper
    # to hand an invalid slot to a method specialized for valid slots.
    checks=[row for row in checks if row[0].get('slot',0)<leases]
    if leases==3:
        checks.extend([({'slot':2},0),({'slot':2,'busy':True},6),
                       ({'slot':2,'alias':count//2},6)])
    n=count//2
    checks.extend([({'length':n,'certified':n},0),({'length':n},3),({'certified':n},3),
                   ({'length':n,'certified':n,'slot':1},0)])
    for i in (0,n//2,n-1):
        checks.extend([({'length':n,'certified':n,'change':i},3),
                       ({'length':n,'certified':n,'alias':i},6)])
for args,want in checks:
    result=run(**args)
    assert result==want,(args,result,want)
print('HES ARM64 protected producer, exact PTEs, alias rejection, bounds and both old hooks OK',
      len(checks)+(3 if dual else 0),'cases')
