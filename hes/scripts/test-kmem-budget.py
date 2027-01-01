"""Evaluate the HES small-VA kernel's actual early claims without accessing hardware."""
import argparse
import tomllib
import re
import struct
import subprocess
import sys
from pathlib import Path

from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_UNMAPPED
from unicorn.arm64_const import (UC_ARM64_REG_PC, UC_ARM64_REG_LR, UC_ARM64_REG_SP,
                                UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_X2,
                                UC_CPU_ARM64_MAX)
from hes_high_ram import ROOT, WINDOW, KMEM_ARGS, VM_PAGE_BYTES, check_budget_args
sys.path.insert(0,str(ROOT/'upstream/kits/XnuPrelink'))
from kc_image import Image

MiB,GiB=1<<20,1<<30
mask=(1<<44)-1
prefix='___startup_kmem_range_spec_'
page=4096  # Mach-O backing and Unicorn mapping granule
vm_shift=VM_PAGE_BYTES.bit_length()-1
segment_alloc=65536+VM_PAGE_BYTES


class Model:
    def __init__(self,kernel):
        self.image=Image(kernel.read_bytes())
        nm=subprocess.check_output(['xcrun','nm','-n',kernel],text=True)
        self.sym={n:int(a,16) for a,n in re.findall(r'(?m)^([0-9a-f]+) [SsDdBbTt] (\S+)$',nm)}
        self.high=self.sym['_kmem_claims'] & ~mask
        self.static={n[len(prefix):]:struct.unpack('<Q',self.image.read(a+16,8))[0]
                     for n,a in self.sym.items() if n.startswith(prefix) and 'block' not in n}
        assert self.static['zones']==16*GiB and self.static['gIOKitPageableFixed']==1536*MiB
        self.addr={k:v&mask for k,v in self.sym.items()}

    def load(self,cpu,access,address,size,value,unused):
        p=address & -page
        full=p|self.high
        assert any(lo<=full<hi for lo,hi in self.image.mapped()),hex(full)
        cpu.mem_map(p,page)
        try:
            cpu.mem_write(p,self.image.read(full,page))
        except ValueError:
            assert any(s['va']+s['filesize']<=full<s['va']+s['size'] for s in self.image.segments)
        return True

    def access(self,address):
        if isinstance(address,str):
            address=self.addr[address]
        if not any(lo<=address<=hi for lo,hi,_ in self.cpu.mem_regions()):
            self.load(self.cpu,0,address,0,0,None)
        return address

    def put(self,name,n,size=8):
        self.cpu.mem_write(self.access(name),n.to_bytes(size,'little'))

    def get(self,name,size=8):
        return int.from_bytes(self.cpu.mem_read(self.access(name),size),'little')

    def step(self,cpu,pc,size,unused):
        if pc==self.addr['_panic']:
            raise AssertionError('unexpected panic from '+hex(cpu.reg_read(UC_ARM64_REG_LR)|self.high))
        if pc==self.addr['_PE_boot_args']:
            # Firmware provides the command line. Run the linked argument parser.
            cpu.reg_write(UC_ARM64_REG_X0,0x30001000)
        elif pc==self.addr['_printf']:
            cpu.reg_write(UC_ARM64_REG_X0,0)
        else:
            return
        cpu.reg_write(UC_ARM64_REG_PC,cpu.reg_read(UC_ARM64_REG_LR))

    def call(self,name,a=0,b=0):
        cpu=self.cpu
        cpu.reg_write(UC_ARM64_REG_X0,a)
        cpu.reg_write(UC_ARM64_REG_X1,b)
        cpu.reg_write(UC_ARM64_REG_LR,0x2000)
        try:
            cpu.emu_start(self.addr[name],0x2000,count=50000)
        except Exception:
            print(name,hex(cpu.reg_read(UC_ARM64_REG_PC)|self.high),file=sys.stderr)
            raise
        assert cpu.reg_read(UC_ARM64_REG_PC)==0x2000 and cpu.reg_read(UC_ARM64_REG_SP)==0x30008000
        return cpu.reg_read(UC_ARM64_REG_X0)

    def claims(self,ram,args):
        self.cpu=cpu=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
        cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
        cpu.hook_add(UC_HOOK_MEM_UNMAPPED,self.load)
        cpu.hook_add(UC_HOOK_CODE,self.step)
        cpu.mem_map(0x30000000,0x10000)
        cpu.reg_write(UC_ARM64_REG_SP,0x30008000)
        line=' '.join(args).encode()
        assert len(line)<1024 and b'\0' not in line
        cpu.mem_write(0x30001000,line+b'\0')
        for name in ('_sane_size','_max_mem','_gPhysSize','_mem_actual'):
            self.put(name,ram)
        self.put('_PAGE_SHIFT_CONST',vm_shift,4)
        self.put('_page_shift',vm_shift,4)
        self.put('_page_size',VM_PAGE_BYTES)
        self.put('_page_mask',VM_PAGE_BYTES-1)
        # Resolve the two data fixups just as the loader will at boot.
        spec=self.addr['___startup_TUNABLES_spec_vm_compression_limit']
        base=min(s['va'] for s in self.image.segments)
        for off,name in ((0,'___startup_TUNABLES_name_vm_compression_limit'),(8,'_vm_compression_limit')):
            assert (self.get(spec+off)&0xfffffffff)+base==self.sym[name]
            self.put(spec+off,self.addr[name])
        assert self.get(spec+16,4)==4
        self.call('_kernel_startup_tunable_init',spec)
        assert self.get('_freezer_incore_cseg_acct',1)==1
        self.call('_vm_compressor_set_size')
        params=dict(a.split('=',1) for a in args if '=' in a)
        assert self.get('_vm_compression_limit',4)==int(params.get('vm_compression_limit',0))
        assert self.get('_vm_num_swap_files_config',4)==int(params.get('vm_max_num_swap_files',5))
        assert self.get('_c_seg_bufsize',4)==65536 and self.get('_c_seg_allocsize',4)==segment_alloc
        self.call('_zone_set_map_sizes')
        self.call('_bsd_exec_setup',2 if ram<8*GiB else ram//(4*GiB))
        values=dict(self.static)
        for name,v in values.items():
            if not v:
                values[name]=self.call(prefix+name+'_block_invoke'+('_2' if name=='mb' else ''))
        assert all(v and not v%VM_PAGE_BYTES for v in values.values()),values
        return values

    def sizes(self,values,hole):
        self.put('_kmem_claim_count',len(values),4)
        for i,v in enumerate(values.values()):
            self.put(self.addr['_kmem_claims']+i*40+16,v)
        self.call('_kmem_add_extra_claims',0,hole)
        count=self.get('_kmem_claim_count',4)
        assert count==len(values)+4
        return [self.get(self.addr['_kmem_claims']+i*40+16) for i in range(len(values),count)]


def check(kernel,args):
    """The largest possible hole is bounded by the linked address and the
    small layout's top minus the physical aperture, before any other costs.
    Exercise several smaller synthetic holes as well. Do not treat the
    extra headroom as a measurement of a live machine's placement."""
    check_budget_args(args)
    m=Model(kernel)
    linked=min(s['va'] for s in m.image.segments)
    assert linked==0xfffffff007004000
    top=0xfffffffc00000000
    upper=top-linked-WINDOW
    old=[v for v in args if v not in KMEM_ARGS]
    # Reproduce the 6 GiB control and the larger, previously failing profile.
    for ram,params,label in ((6*GiB,old,'prior 6 GiB'),(WINDOW,old,'uncapped high'),
                             (WINDOW,args,'bounded high')):
        values=m.claims(ram,params)
        total=sum(values.values())+GiB
        assert len(values)==9
        print(f'{label}: fixed claims incl. I/O {total/MiB:.2f} MiB, '
              f'compressor VA {values["compressor"]/MiB:.2f} MiB, '
              f'in-core segments {m.get("_c_segments_incore_limit",4)}, '
              f'total segments {m.get("_c_segments_limit",4)}')
        largest=top-linked-ram
        if label=='uncapped high':
            assert total>upper
            # Even the upper bound fails. The 1 GiB example exercises the
            # wrapped size visible on the device. It does not infer the slide.
            for space in (largest,48*GiB-ram-GiB,48*GiB-ram-2*GiB):
                sizes=m.sizes(values,space)
                assert sizes[0]==GiB and sizes[1]>>32==0x55555555
                assert all(n>space for n in sizes[1:])
                print(f'  reproduced oversized pointer claim {sizes[1]:#x} for hole {space:#x}')
            continue
        if label=='bounded high':
            assert values['compressor']<5*GiB+MiB and total<24*GiB
            assert m.get('_compressor_pool_size')==4*GiB
            assert m.get('_c_segments_incore_limit',4)==4*GiB//segment_alloc
            assert m.get('_c_segments_limit',4)==4*GiB//segment_alloc + GiB//segment_alloc
        smallest=1<<64
        # Demand size and rounded dynamic ranges never exceed the space,
        # regardless of permutation, over this 4 GiB placement sweep.
        for cost in [i*64*MiB+j*VM_PAGE_BYTES for i in range(64) for j in (0,1,2,511)]+[4*GiB]:
            hole=largest-cost
            sizes=m.sizes(values,hole)
            assert sizes[0]==GiB and total<hole
            assert all(x and x%VM_PAGE_BYTES==0 for x in sizes)
            assert 0<=hole-sum(values.values())-sum(sizes)<2*VM_PAGE_BYTES
            smallest=min(smallest,*sizes[1:])
        assert smallest>2*GiB
        print(f'  257 synthetic placements fit, minimum dynamic range {smallest/MiB:.2f} MiB')
    # Check smaller managed sizes, including loss of trailing memory to UEFI.
    for ram in (WINDOW-32*MiB,WINDOW-256*MiB,12*GiB,10*GiB,8*GiB):
        values=m.claims(ram,args)
        space=upper-4*GiB
        sizes=m.sizes(values,space)
        assert min(sizes[1:])>2*GiB and sum(values.values())+sum(sizes)<=space
    other_page = 4096 if VM_PAGE_BYTES == 16384 else 16384
    other_limit = f'vm_compression_limit={4*GiB//other_page}'
    mismatched = [other_limit if a==KMEM_ARGS[0] else a for a in args]
    for bad in (old,mismatched,args+list(KMEM_ARGS),args+['maxmem=12288'],args+['vm_compressor=4'],
                args+['vm_max_num_swap_files=4'],args+['kern.compressor_pool_multiplier=2']):
        try:
            check_budget_args(bad)
        except AssertionError:
            continue
        raise AssertionError('unsafe or ambiguous high memory arguments accepted')
    print('Linked ARM64 tunable parsing, compressor/freezer, static and dynamic claims OK')


if __name__=='__main__':
    if not __debug__:
        raise SystemExit('requires assertions')
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build',type=Path)
    build=parser.parse_args().build
    payload=build/'hes-d121/decoded.img'
    raw=subprocess.check_output(['mtype','-i',payload,'::EFI/UniXNU/unixnu.toml'])
    manifest=tomllib.loads(raw.decode())
    entry,=[e for e in manifest['entry'] if e['id']==manifest['boot']['default']]
    assert entry['id']=='xnu' and entry['path']=='Payloads/kernel.macho'
    kernel=build/'d121-work/kernel.macho'
    assert kernel.read_bytes()==subprocess.check_output(['mtype','-i',payload,'::EFI/UniXNU/'+entry['path']])
    check(kernel,entry['args'].split())
