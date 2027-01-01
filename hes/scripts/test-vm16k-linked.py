"""Replay the linked HES VM16K A840 page probe and UFS client address checks."""
import hashlib
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import tomllib

from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_UNMAPPED
from unicorn.arm64_const import (UC_ARM64_REG_SP, UC_ARM64_REG_LR, UC_ARM64_REG_PC,
                                UC_ARM64_REG_X0, UC_CPU_ARM64_MAX)
import hes_lzma
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'upstream/kits/XnuPrelink'))
from kc_image import Image

MASK=(1<<44)-1
BASE=0x30000000
STOP=0x2000
ALIAS=0xfffffff400000000
BUS=0x8d0000000

class Replay:
    def __init__(self, kernel):
        self.image=Image(kernel.read_bytes())
        nm=subprocess.check_output(['xcrun','nm','-n',kernel],text=True)
        self.sym={k:int(a,16) for a,k in re.findall(r'(?m)^([0-9a-f]+) [SsTtDdBb] (\S+)$',nm)}
        self.top=self.sym['_hesWideClient'] & ~MASK
        self.cpu=cpu=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
        cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
        cpu.mem_map(BASE,0x10000)
        cpu.hook_add(UC_HOOK_MEM_UNMAPPED,self.load)
        cpu.hook_add(UC_HOOK_CODE,self.step)
        self.loaded=set()
        self.calls={}
        self.sysregs={}
        for key,value,width in (('_page_shift',14,4),('_PAGE_SHIFT_CONST',14,4),('_page_size',16384,8)):
            self.setvar(key,value,width)

    def addr(self, prefix, contains=''):
        if prefix in self.sym and not contains:
            return self.sym[prefix]&MASK
        result,=[v&MASK for k,v in self.sym.items() if k.startswith(prefix) and contains in k]
        return result

    def load(self, cpu, access, address, size, value, userdata):
        page=address & ~4095
        assert page>=1<<32 and page not in self.loaded,hex(page)
        self.loaded.add(page)
        actual=page|self.top
        try:
            data=self.image.read(actual,4096)
        except ValueError:
            seg,=[s for s in self.image.segments if s['name']=='__DATA'
                  and s['va']<=actual and actual+4096<=s['va']+s['size']]
            length=max(0,seg['va']+seg['filesize']-actual)
            assert length<4096
            data=(self.image.read(actual,length) if length else b'')+bytes(4096-length)
        cpu.mem_map(page,4096)
        cpu.mem_write(page,data)
        return True

    def setvar(self,name,value,width):
        va=self.addr(name)
        if va&~4095 not in self.loaded:
            self.load(self.cpu,None,va,None,None,None)
        self.cpu.mem_write(va,value.to_bytes(width,'little'))

    def step(self,cpu,pc,size,userdata):
        if pc in self.calls:
            result=self.calls[pc](cpu.reg_read(UC_ARM64_REG_X0))
            if result is not None:
                cpu.reg_write(UC_ARM64_REG_X0,result)
            cpu.reg_write(UC_ARM64_REG_PC,cpu.reg_read(UC_ARM64_REG_LR))
        elif self.sysregs:
            op=int.from_bytes(cpu.mem_read(pc,4),'little')
            reg=op & ~31
            if reg in self.sysregs:
                cpu.reg_write(UC_ARM64_REG_X0+(op&31),self.sysregs[reg])
                cpu.reg_write(UC_ARM64_REG_PC,pc+4)

    def call(self,start,*args):
        cpu=self.cpu
        cpu.reg_write(UC_ARM64_REG_LR,STOP)
        cpu.reg_write(UC_ARM64_REG_SP,BASE+0xf000)
        for i,arg in enumerate(args):
            cpu.reg_write(UC_ARM64_REG_X0+i,arg)
        try:
            cpu.emu_start(start,STOP,count=50000)
        except Exception:
            print('Replay PC',hex(cpu.reg_read(UC_ARM64_REG_PC)|self.top))
            raise
        assert cpu.reg_read(UC_ARM64_REG_PC)==STOP
        assert cpu.reg_read(UC_ARM64_REG_SP)==BASE+0xf000
        return cpu.reg_read(UC_ARM64_REG_X0)&0xffffffff

    def pager(self):
        # Exercise the actual vm_object offset check. The synthetic object is
        # private and non-contiguous in this XNU revision. Stub page allocation
        # and locks, leaving XNU to check offsets and decide whether to insert.
        populate=self.addr('_vm_object_populate_with_private')
        obj=BASE+0x5000
        page=BASE+0x6000
        def insert(_):
            inserted.append(self.cpu.reg_read(UC_ARM64_REG_X0+2))
        self.calls={self.addr('__Z21lck_rw_lock_exclusiveP8lck_rw_s'):lambda _:None,
                    self.addr('__Z11lck_rw_doneP8lck_rw_s'):lambda _:None,
                    self.addr('_vm_page_lookup'):lambda _:0,
                    self.addr('_vm_page_create_private'):lambda _:page,
                    self.addr('_vm_page_insert'):insert}
        for shift in (12,14):
            self.setvar('_PAGE_SHIFT_CONST',shift,4)
            self.setvar('_page_shift',shift,4)
            self.setvar('_page_size',1<<shift,8)
            for off in range(0,0x10000,4096):
                inserted=[]
                self.cpu.mem_write(obj,bytes(1024))
                self.cpu.mem_write(obj+0x7d,b'\x20')
                self.cpu.mem_write(page,bytes(1024))
                kr=self.call(populate,obj,off,BUS>>shift,1<<shift)
                if off&((1<<shift)-1):
                    assert kr==5 and not inserted,(shift,off,kr,inserted)
                else:
                    assert kr==0 and inserted==[off],(shift,off,kr,inserted)
        print('Linked XNU: 4/16 KiB private pager offsets, including 0xf000 rejection on VM16K OK')

    def gpu(self):
        query=self.addr('__Z25NativeAdrenoQueryCpuPages')
        self.calls={self.addr('__disable_preemption'):lambda _:None,
                    self.addr('__enable_preemption'):lambda _:None,
                    self.addr('_vm_map_page_size'):lambda _:self.map_page}
        for t0 in range(4):
            for t1 in range(4):
                for self.map_page,ttbr,enabled in ((16384,0x10001000,1),(4096,0x10001000,1),
                        (16384,0x10001002,1),(16384,0,1),(16384,0x10001000,0)):
                    tcr=(t0<<14)|(t1<<30)
                    self.sysregs={0xd5382040:tcr,0xd5382000:0,0xd5382020:ttbr,0xd5381000:enabled}
                    status=self.call(query,BASE)
                    actual=struct.unpack('<6Q',self.cpu.mem_read(BASE,48))
                    assert actual==(tcr,0,ttbr,enabled,16384,self.map_page),actual
                    expected=(t0==0 and t1==2 and self.map_page==16384 and ttbr==0x10001000 and enabled)
                    assert (status==0)==bool(expected),(actual,hex(status))
        self.sysregs={}
        print('Linked A840: 80 translation, backing, map, TTBR1 and MMU cases OK')

    def ufs(self):
        cpu=self.cpu
        closure=BASE+0x100
        scratch=BASE+0x1000
        target=BASE+0x6000
        view=BASE+0x8000
        def alias(pa):
            aliases.append(pa)
            return ALIAS+pa-BUS
        def writable(va):
            probes.append(va)
            return 0 if fault=='readonly' else BUS+va-ALIAS
        def managed(pn):
            pages.append(pn)
            return int(fault!='unmanaged')
        def cache(pn):
            caches.append(pn)
            return 1 if fault=='cache' else 2
        self.calls={self.addr('_pmap_valid_page'):managed,self.addr('_pmap_cache_attributes'):cache,
                    self.addr('_phystokv'):alias,self.addr('_mmu_kvtop_wpreflight'):writable}
        total=0
        for name in ('hesRootClient','hesWideClient'):
            helper=self.addr('__ZL18hesClientAddresses',name)
            for off in (0,4096,8192,12288,0xf000):
                for n in (9,56) if name=='hesWideClient' else (9,256):
                    for fault in ('none','unmanaged','cache','readonly'):
                        aliases,probes,pages,caches=[],[],[],[]
                        pa=[BUS+off+4096*i+(0x14000 if i>=7 else 0) for i in range(n)]
                        if name=='hesRootClient':
                            cpu.mem_write(closure,struct.pack('<Q',scratch))
                            cpu.mem_write(scratch+0x2800,struct.pack('<%dQ'%n,*pa))
                        else:
                            # Captures point to the split index and the two Scatter arrays.
                            cpu.mem_write(closure,struct.pack('<3Q',scratch,scratch+16,scratch+16+28*8))
                            cpu.mem_write(scratch,struct.pack('<I',min(28,n)))
                            cpu.mem_write(scratch+16,struct.pack('<%dQ'%n,*pa))
                        cpu.mem_write(view,bytes(8))
                        cpu.mem_write(target,bytes(8*n))
                        # No descriptor methods may be called on this path. The
                        # descriptor is intentionally left outside mapped memory.
                        rc=self.call(helper,0x20000000,0,off,n,closure,target,view)
                        assert not any(cpu.mem_read(view,8))
                        if fault=='none':
                            expect=list(dict.fromkeys(p>>14 for p in pa))
                            out=list(struct.unpack('<%dQ'%n,cpu.mem_read(target,8*n)))
                            assert rc==0 and pages==caches==expect,(pages,expect,rc)
                            assert aliases==pa and probes==out==[ALIAS+p-BUS for p in pa]
                        else:
                            assert rc==2 and pages==[pa[0]>>14],(fault,rc,pages)
                            assert bool(caches)==(fault!='unmanaged')
                            assert bool(aliases)==bool(probes)==(fault=='readonly')
                            assert not any(cpu.mem_read(target,8*n))
                        total+=1
        print('Linked UFS:',total,'wide and root cases, 16 KiB ppnums, 4 KiB aliases and no pager on miss OK')


def verify(kernel):
    replay=Replay(kernel)
    replay.pager()
    replay.ufs()
    replay.gpu()


if __name__=='__main__':
    if not __debug__:
        raise SystemExit('requires assertions')
    path=Path(sys.argv[1])
    if path.is_dir():
        path,=(path/'release').glob('*Render-boot_a.img')
    if path.name=='kernel.macho':
        verify(path)
    else:
        boot=path.read_bytes()
        assert boot.startswith(b'ANDROID!') and len(boot)==0x102000+hes_lzma.LEGACY_STORED
        with tempfile.TemporaryDirectory() as tmp:
            work=Path(tmp)
            (work/'packed').write_bytes(boot[0x102000:])
            hes_lzma.decode(work/'packed',work/'fat.img')
            def get(file):
                return subprocess.check_output(['mtype','-i',work/'fat.img','::EFI/UniXNU/'+file])
            cfg=tomllib.loads(get('unixnu.toml').decode())
            entry,=[e for e in cfg['entry'] if e['id']==cfg['boot']['default']]
            args=entry['args'].split()
            assert [a for a in args if a.startswith('vm_compression_limit=')]==['vm_compression_limit=262144']
            assert not any(a.startswith(('cs-lazy=','data-persist=','native-ufs-root-writes=')) for a in args)
            assert entry['path']=='Payloads/kernel.macho'
            kernel=work/'kernel.macho'
            kernel.write_bytes(get(entry['path']))
            verify(kernel)
        print('VM16K release',hashlib.sha256(boot).hexdigest())
