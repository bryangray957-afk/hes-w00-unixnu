"""ARM64 replay of the HES daily UniXNU menu using the firmware's own PE and linker map."""
from pathlib import Path
import re, struct, subprocess, sys, tomllib
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm64_const import UC_ARM64_REG_PC, UC_ARM64_REG_LR, UC_ARM64_REG_SP, UC_ARM64_REG_X0

def check(fw, fat):
    text=(fw/'AARCH64/UniXNUPkg/Application/UniXNU/UniXNU/DEBUG/UniXNU.map').read_text()
    symbols={name:int(ptr,16) for ptr,name in re.findall(r'(?m)^([0-9a-fA-F]+) 00000000\s+0\s+(\w+)$',text)}
    pe=(fw/'AARCH64/UniXNU.efi').read_bytes()
    config=tomllib.loads(subprocess.check_output(['mtype','-i',fat,'::EFI/UniXNU/unixnu.toml']).decode())
    entries=config['entry']
    assert [x['id'] for x in entries]==['xnu','reset','shutdown']
    assert [e.get('action') for e in entries[1:]]==['reset','shutdown']
    assert config['boot']=={'default':'xnu','timeout':3}
    assert entries[0]['title']=='macOS 27.3 (HES-W00)' and entries[0]['args'].split().count('-v')==1
    assert not config.get('ui') and entries[0]['type']=='xnu'
    def execute(conin=False, failure=None):
        u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
        u.mem_map(0x1000,0xff000)
        u.mem_map(0x100000,0x3000000)
        def reg(i):return u.reg_read(UC_ARM64_REG_X0+i)
        def q(addr,*vals):u.mem_write(addr,struct.pack('<'+'Q'*len(vals),*vals))
        def readq(addr):return struct.unpack('<Q',u.mem_read(addr,8))[0]
        def wide(addr,s):u.mem_write(addr,(s+'\0').encode('utf-16le'))
        def readwide(addr):return bytes(u.mem_read(addr,512)).decode('utf-16le','ignore').partition('\0')[0]
        p=struct.unpack_from('<I',pe,0x3c)[0]
        sig,machine,count=struct.unpack_from('<IHH',pe,p)
        assert (sig,machine)==(0x4550,0xaa64)
        off=p+24+struct.unpack_from('<H',pe,p+20)[0]
        for i in range(count):
            rva,size,loc=struct.unpack_from('<III',pe,off+40*i+12)
            u.mem_write(rva,pe[loc:loc+size])
        st,bs,gop,ui,config_ptr,items,pool,done=0x110000,0x120000,0x130000,0x140000,0x150000,0x160000,0x300000,0x210000
        q(symbols['gST'],st)
        q(symbols['gBS'],bs)
        # EFI_SYSTEM_TABLE, optional virtual console input with no physical keys.
        if conin:
            q(st+0x30,st+0x100)
            q(st+0x110,0x23)
        # These offsets belong to the active AArch64 UniXNULib build.
        # The menu code draws the frame, text and status using its real glyphs.
        # HES GOP portrait defaults from UniXNUUiInit, no touch dependency.
        u.mem_write(ui,struct.pack('<QQIIQB',0,gop,1440,2304,5,1))
        q(ui+0x28,120)
        wide(ui+0xb0,'drivers 0 loaded / 0 failed    kits 0    acpi 0')
        q(config_ptr,config['boot']['timeout'],0,0,10)
        q(config_ptr+0x28,0x170000,0,1,1000)
        wide(0x170000,'UniXNU')
        q(config_ptr+0xc0,0x171000)
        wide(0x171000,'HESESP')
        q(config_ptr+0xa8,items,len(entries))
        # UNIXNU_ENTRY (id, CHAR16 title, type, action), 152 bytes per entry.
        for i,e in enumerate(entries):
            a=0x180000+i*0x1000
            q(items+0x98*i,a,a+0x100,3 if not i else (i<<32)+2)
            u.mem_write(a,(e['id']+'\0').encode('ascii'))
            wide(a+0x100,e['title'])
        waits=[]; timers=[]; blits=[]; labels=[]; countdown=[]; entries_seen=[]
        # EFI_BOOT_SERVICES AllocatePool, FreePool, timer and event functions.
        stubs={0x40:'alloc',0x48:'free',0x50:'create',0x58:'timer',0x60:'wait',0x70:'close',0x138:'locate'}
        hooks={0x200000+off:name for off,name in stubs.items()}
        for off in stubs:q(bs+off,0x200000+off)
        hooks[0x200800]='blt';q(gop+16,0x200800)
        for name in ('UniXNULog','UniXNUUiDrawEntry','UniXNUUiDrawStatus','DrawText','DebugAssert'):
            hooks[symbols[name]]=name
        closed=[]
        def intercept(uc,pc,size,data):
            nonlocal pool
            name=hooks[pc]
            ret=0
            if name=='alloc':
                q(reg(2),pool);pool+=(reg(1)+15)&~15
                assert pool<0x2c00000
            elif name=='create':
                if failure=='create': ret=(1<<63)+9
                else: q(reg(4),0x42)
            elif name=='timer':
                timers.append((reg(0),reg(1),reg(2)))
                if failure=='timer': ret=(1<<63)+7
            elif name=='wait':
                assert reg(0)==1+int(conin) and readq(reg(1))==0x42
                waits.append(0)
                assert len(waits)<40
                q(reg(2),0)
            elif name=='close':closed.append(reg(0))
            elif name=='locate':ret=(1<<63)+14
            elif name=='blt':
                w,h=reg(7),readq(uc.reg_read(UC_ARM64_REG_SP))
                x,y=reg(5),reg(6)
                assert 0<w<=1440-x and 0<h<=2304-y and reg(2) in (0,2),(reg(2),x,y,w,h)
                blits.append((x,y,w,h))
            elif name=='UniXNUUiDrawEntry':
                entries_seen.append((reg(2),reg(3)&1));return
            elif name=='UniXNUUiDrawStatus':
                if reg(1)==0:countdown.append(readwide(reg(2)))
                return
            elif name=='DrawText':
                labels.append(readwide(reg(3)));return
            elif name=='DebugAssert':raise AssertionError((bytes(u.mem_read(reg(0),256)).split(b'\0')[0][-40:],reg(1),bytes(u.mem_read(reg(2),196)).split(b'\0')[0],labels[:8]))
            else:assert name in ('UniXNULog','free'),name
            uc.reg_write(UC_ARM64_REG_X0,ret)
            uc.reg_write(UC_ARM64_REG_PC,uc.reg_read(UC_ARM64_REG_LR))
        for pc in hooks:
            if pc>=0x200000: u.mem_write(pc,b'\xc0\x03\x5f\xd6')
            u.hook_add(UC_HOOK_CODE,intercept,begin=pc,end=pc)
        for i,val in enumerate((ui,config_ptr,1)):u.reg_write(UC_ARM64_REG_X0+i,val)
        u.reg_write(UC_ARM64_REG_SP,0x3000000)
        u.reg_write(UC_ARM64_REG_LR,done)
        u.reg_write(UC_ARM64_REG_PC,symbols['UniXNUMenuRun'])
        try:u.emu_start(symbols['UniXNUMenuRun'],done,count=50000000)
        except Exception:
            print('firmware test PC',hex(u.reg_read(UC_ARM64_REG_PC)), 'previous LR',hex(u.reg_read(UC_ARM64_REG_LR)))
            raise
        assert u.reg_read(UC_ARM64_REG_PC)==done and reg(0)==0
        assert entries_seen==[(0,1),(1,0),(2,0)] and (0,0,1440,2304) in blits
        assert all(e['title'] in labels for e in entries)
        if failure:
            assert not waits and not countdown
            assert closed==([] if failure=='create' else [0x42])
            print('ARM64 UniXNU', 'CreateEvent' if failure=='create' else 'SetTimer', 'failure returns default without waiting OK')
            return
        assert len(waits)==30 and timers==[(0x42,1,1000000),(0x42,0,0)] and closed==[0x42]
        assert countdown==[f"Booting {entries[0]['title']} in {s} s" for s in (3,2,1)]
        assert all(s in labels for s in countdown)
        print('ARM64 UniXNU 1440x2304 portrait,', 'virtual console' if conin else 'no keyboard',len(blits),'in-bounds GOP blits, 3-2-1, automatic XNU selection OK')
    execute()
    execute(True)
    execute(failure='create')
    execute(failure='timer')

if __name__=='__main__':
    if not __debug__: raise SystemExit('requires assertions')
    check(*map(Path,sys.argv[1:]))
