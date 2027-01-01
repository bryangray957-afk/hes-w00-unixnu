"""Execute the final image's ARM64 reset function with simulated SPMI v8 and trapped SMC."""
from pathlib import Path
import sys,subprocess,re,struct
from unicorn import Uc,UC_ARCH_ARM64,UC_MODE_ARM,UC_HOOK_CODE,UC_HOOK_MEM_WRITE
from unicorn.arm64_const import UC_ARM64_REG_SP,UC_ARM64_REG_LR,UC_ARM64_REG_X0,UC_ARM64_REG_X1,UC_ARM64_REG_X2,UC_ARM64_REG_X3,UC_ARM64_REG_PC
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'upstream/kits/XnuPrelink'))
from kc_image import Image
path=Path(sys.argv[1])
image=Image(path.read_bytes())
sym=subprocess.check_output(['xcrun','nm','-n',path],text=True)
def address(label):
    return int(re.search(r'(?m)^([0-9a-f]+) [SsTtBbDd] _'+label+'$',sym)[1],16)
prepare=address('hes_fb_prepare')
commit=address('hes_desktop_fastboot')
kernel=address('reboot_kernel')
mapper=address('ml_io_map')
def signed(v,n):
    return v-(1<<n) if v&(1<<(n-1)) else v
def target(pc,word):
    return pc+signed(word&0x3ffffff,26)*4
def calls(pc):
    data=image.read(pc,4096)
    return [target(pc+i,w) for i in range(0,len(data),4)
            if (w:=struct.unpack_from('<I',data,i)[0])>>26==0x25]
links=calls(kernel)
assert links.count(prepare)==links.count(commit)==1
# Relocate linked code and BSS by the same page-aligned delta.
bias=prepare-0x2000000-(prepare&4095)
entry=prepare-bias
finish=commit-bias
busy=address('hes_spmi_busy')-bias
code=image.read(prepare&~4095,0x3000)
core=0xc400000
ids=0xc403000
owner=0xc42a000
idx=0x1d4
obs=0xc4c0000+32*idx
ch=0xc900000+512*idx
end=0x101000
def scenario(mode):
    u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    from unicorn.arm64_const import UC_CPU_ARM64_MAX
    u.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
    u.mem_map(0x100000,0x2000)
    u.mem_map(0x2000000,0x3000)
    u.mem_write(0x2000000,code)
    u.mem_map(mapper-bias&~4095,4096)
    # Only the pages addressed by ADRP are candidates for simulated globals.
    pages={busy&~4095}
    for i in range(entry-0x2000000,finish-0x2000000+640,4):
        w=struct.unpack_from('<I',code,i)[0]
        if w&0x9f000000==0x90000000:
            off=signed(((w>>29)&3)|(((w>>5)&0x7ffff)<<2),21)
            pages.add((0x2000000+i&~4095)+off*4096)
    for page in pages:
        if not 0x2000000<=page<0x2003000:u.mem_map(page,4096)
    regs={core:4096,ids:8192,owner:8192,obs&~4095:4096,ch&~4095:4096}
    for p,n in regs.items():u.mem_map(p,n)
    def put(at,val):u.mem_write(at,struct.pack('<I',val))
    put(core,0x80000001 if mode!='version' else 0)
    put(core+4,2048)
    put(ids+idx*4,0x71 if mode!='identity' else 0)
    if mode=='duplicate':put(ids+4,0x71)
    if mode=='owner':put(owner+idx*4,4)
    events=[]
    mappings=[]
    if mode in ('busy','retry'):put(busy,1)
    def locked():return struct.unpack('<I',bytes(u.mem_read(busy,4)))[0]
    def step(u,addr,size,_):
        if addr==mapper-bias:
            pa=u.reg_read(UC_ARM64_REG_X0)
            assert regs[pa]==u.reg_read(UC_ARM64_REG_X1)
            assert pa not in mappings
            mappings.append(pa)
            u.reg_write(UC_ARM64_REG_X0,0 if mode=='unmapped' and pa==core else pa)
            u.reg_write(UC_ARM64_REG_PC,u.reg_read(UC_ARM64_REG_LR))
        elif bytes(u.mem_read(addr,4))==bytes.fromhex('030000d4'):
            fn=u.reg_read(UC_ARM64_REG_X0)
            if fn==0x8400000a:
                assert u.reg_read(UC_ARM64_REG_X1)==0x84000009
                u.reg_write(UC_ARM64_REG_X0,int(mode=='unsupported'))
            else:
                assert fn==0x84000009 and events[-2:]==['write','read']
                assert not any(u.reg_read(r) for r in [UC_ARM64_REG_X1,UC_ARM64_REG_X2,UC_ARM64_REG_X3])
                events.append('reset')
            u.reg_write(UC_ARM64_REG_PC,addr+4)
    def write(u,access,addr,size,val,_):
        if addr<core:return
        assert size==4
        assert locked()==1
        if addr==obs:
            assert val==0x8000480
            events.append('read')
            put(obs+8,3 if mode=='read-error' else 1)
            put(obs+24,4 if ('write' in events and mode!='bad-readback') or mode=='nonzero' or (mode=='changed' and len(events)>1) else 0)
        elif addr==ch+16:
            assert val==4
            events.append('data')
            if mode=='lost':put(owner+idx*4,1)
        else:
            assert addr==ch and val==0x480
            events.append('write')
            put(ch+8,0 if mode=='timeout' else 3 if mode=='denied' else 1)
    u.hook_add(UC_HOOK_CODE,step)
    u.hook_add(UC_HOOK_MEM_WRITE,write)
    def run(pc):
        u.reg_write(UC_ARM64_REG_SP,end)
        u.reg_write(UC_ARM64_REG_LR,end)
        u.emu_start(pc,end,count=1500000)
        assert u.reg_read(UC_ARM64_REG_PC)==end
        return u.reg_read(UC_ARM64_REG_X0)
    run(finish)
    assert not events
    result=run(entry)
    if mode in ('busy','retry'):
        assert result==6 and locked()==1 and not events and len(mappings)==5
        if mode=='retry':
            put(busy,0)
            result=run(entry)
            assert not result and len(mappings)==5
    assert bool(result)==(mode in ('version','identity','owner','duplicate','unmapped','nonzero','read-error','unsupported','busy')),(mode,result)
    assert locked()==(mode=='busy')
    if mode=='late-busy':put(busy,1)
    run(finish)
    assert locked()==(mode in ('busy','late-busy'))
    if mode=='late-busy':put(busy,0)
    last=events.copy()
    run(finish)
    assert events==last and events.count('write')==int(mode in ('ok','retry','timeout','denied','bad-readback')),(mode,events)
    assert events.count('reset')==int(mode in ('ok','retry')),(mode,events)
    if mode in ('ok','retry'):assert events==['read','read','data','write','read','reset']
for mode in 'version identity owner duplicate unmapped nonzero read-error unsupported lost changed timeout denied bad-readback ok busy late-busy retry'.split():
    scenario(mode)
print('Linked ARM64 shutdown path, 17 SPMI/PSCI simulations, lock, cached maps and single SDAM write OK')
