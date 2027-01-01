"""Replay HES .117's ARM64 gauge and model builders offline. No hardware I/O."""
import functools
from pathlib import Path
import re
import struct
import subprocess
import sys
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm64_const import (UC_ARM64_REG_X0, UC_ARM64_REG_LR, UC_ARM64_REG_PC,
                                 UC_ARM64_REG_SP, UC_CPU_ARM64_MAX)

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root/'hes/daily'))
modules = root/'private/hes-android/stock-117/tree/vendor_dlkm/lib/modules'
dt = root/'private/live.dtb'
node = '/adsp_fuelgauge/qbg_0'
TEXT, RODATA, END, STACK, HEAP = 0x100000, 0x200000, 0x300000, 0x320000, 0x340000

@functools.lru_cache(None)
def prop(key, name=node, fmt='-ts'):
    return subprocess.check_output(['fdtget',fmt,dt,name,key],text=True).strip().split()

class Driver:
    def __init__(self, module):
        cpu = self.cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
        cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
        cpu.mem_map(0, 0x1000)
        cpu.mem_map(TEXT, 0x300000)
        cpu.reg_write(UC_ARM64_REG_SP, STACK)
        self.reloc = {}
        with (modules/(module+'.ko')).open('rb') as f:
            elf = ELFFile(f)
            sym = elf.get_section_by_name('.symtab')
            self.fn = {s.name:TEXT+s['st_value'] for s in sym.iter_symbols()
                       if s['st_shndx']==elf.get_section_index('.text')}
            cpu.mem_write(TEXT, elf.get_section_by_name('.text').data())
            cpu.mem_write(RODATA, elf.get_section_by_name('.rodata.str1.1').data())
            for r in elf.get_section_by_name('.rela.text').iter_relocations():
                s = sym.get_symbol(r['r_info_sym'])
                ref = s.name or elf.get_section(s['st_shndx']).name
                self.reloc[TEXT+r['r_offset']] = r['r_info_type'], ref, r['r_addend']+s['st_value']
        cpu.hook_add(UC_HOOK_CODE, self.step)
        self.messages = []
        self.tmp = HEAP + 0x20000

    def string(self, value):
        self.tmp += 128
        assert len(value) < 128 and self.tmp < HEAP+0x80000
        self.cpu.mem_write(self.tmp, value.encode()+b'\0')
        return self.tmp

    def step(self, cpu, pc, size, unused):
        # BSP hooks have no access to a real transport, driver or PMIC.
        if pc == self.fn.get('hihonor_oem_glink_oem_write'):
            buf, size = [cpu.reg_read(UC_ARM64_REG_X0+i) for i in range(2)]
            assert size in (532,8020)
            self.messages.append(bytes(cpu.mem_read(buf,size)))
            cpu.reg_write(UC_ARM64_REG_X0,0)
            cpu.reg_write(UC_ARM64_REG_PC,cpu.reg_read(UC_ARM64_REG_LR))
            return
        if pc not in self.reloc:
            return
        kind, ref, offset = self.reloc[pc]
        if kind == 283:  # CALL26
            result = self.bsp(ref, *(cpu.reg_read(UC_ARM64_REG_X0+i) for i in range(6)))
            cpu.reg_write(UC_ARM64_REG_X0,result & ((1<<64)-1))
            cpu.reg_write(UC_ARM64_REG_LR,pc+4)
        elif kind != 275:  # materialise a complete address or a disabled log flag
            reg = cpu.mem_read(pc,1)[0]&31
            assert reg < 29
            if kind == 277 and ref == '.rodata.str1.1':
                value = RODATA+offset
            else:
                assert kind in (278,285,286) and ref in ('.data','kmalloc_caches'), (kind,ref)
                value=0
            cpu.reg_write(UC_ARM64_REG_X0+reg,value)
        cpu.reg_write(UC_ARM64_REG_PC,pc+4)

    def bsp(self, name, a,b,c,d,e,f):
        mem = self.cpu.mem_write
        def read(ptr):
            return bytes(self.cpu.mem_read(ptr,64)).split(b'\0',1)[0].decode()
        def put(ptr,value,width=4):
            mem(ptr,value.to_bytes(width,'little',signed=value<0))
        if name=='adsp_fg_get_role_by_fg_name':
            assert read(a)=='qbg_0'
            return 0
        if name=='power_dts_read_u32':
            key=read(c)
            put(d,int(prop(key, node, '-tu')[0]) if key in self.keys else e)
            return 0
        if name=='__kmalloc_cache_noprof':
            assert c in (560,8020)
            mem(HEAP,bytes(c))
            return HEAP
        if name=='kfree':
            assert a==HEAP
            return 0
        if name=='snprintf':
            assert read(c)=='%s' and b==32
            s=read(d).encode()
            mem(a,s+b'\0')
            return len(s)
        if name=='memcpy':
            mem(a,bytes(self.cpu.mem_read(b,c)))
            return a
        if name=='memset':
            mem(a,bytes([b])*c)
            return a
        if name=='of_property_read_variable_u32_array':
            assert d==1
            put(c,int(prop(read(b),node,'-tu')[0]))
            return 1
        if name=='of_property_read_string_helper':
            values=prop(read(b))
            if not c:
                return len(values)
            assert d==1
            put(c,self.string(values[e]),8)
            return 1
        if name=='strcmp':
            return int(read(a)!=read(b))
        if name=='kstrtoll':
            put(c,int(read(a),b),8)
            return 0
        if name=='power_dts_read_string_array':
            vals=prop(read(c))
            assert len(vals)==e*f
            for i,v in enumerate(vals):
                put(d+4*i,int(v))
            return len(vals)
        if name=='coul_cali_get_para':
            assert b==0 and a in (0,1)
            put(c,self.cal[4*a])
            return 0
        if name=='coul_cali_get_fg_reg_info':
            put(a,self.reg[0])
            put(b,self.reg[1])
            return 0
        if name=='bat_model_get_brand':
            return self.string(self.model[0])
        if name=='bat_model_get_design_fcc':
            return int(prop('design_fcc','/battery_model','-tu')[0])
        if name=='bat_model_get_vbat_max':
            return int(self.model[2])
        if name=='bat_model_is_support_mos_temp':
            return 0
        if name=='strnlen':
            return min(len(read(a)),b)
        if name=='sized_strscpy':
            txt=read(b).encode()
            assert len(txt)+1<=c
            mem(a,txt+b'\0')
            return len(txt)
        raise AssertionError(name)

    def run(self, func, *args):
        cpu=self.cpu
        cpu.reg_write(UC_ARM64_REG_LR,END)
        for i,v in enumerate(args):
            cpu.reg_write(UC_ARM64_REG_X0+i,v)
        cpu.emu_start(self.fn[func],END,count=30000)
        assert cpu.reg_read(UC_ARM64_REG_PC)==END and cpu.reg_read(UC_ARM64_REG_SP)==STACK
        return cpu.reg_read(UC_ARM64_REG_X0)

def replay():
    name=prop('bat_id_table','/battery_model')[0]
    gauge=Driver('adsp_fuelgauge_mod')
    gauge.keys=set(subprocess.check_output(['fdtget','-p',dt,node],text=True).split())
    power,=[s for s in prop('bootargs','/chosen') if s.startswith('power_common.pow_msg=')]
    def cali(tag):
        return [int(v,16) for v in re.search(tag+r':([^;]+)',power)[1].split(',')]
    gauge.cal,gauge.reg=cali('fg_cali'),cali('fg_reg')
    n=HEAP+0x10000
    gauge.cpu.mem_write(n,struct.pack('<Q',gauge.string('qbg_0')))
    assert gauge.run('qbg_parse_para',n,gauge.string(name),n+32,n+40,0)==0
    addr,size=struct.unpack('<QI',gauge.cpu.mem_read(n+32,12))
    assert addr==HEAP and size==560
    data=bytes(gauge.cpu.mem_read(addr,size))
    batt=Driver('adsp_battery')
    batt.model=name.split('_')
    batt.run('adsp_battery_parse_batt_model',n)
    model=bytes(batt.cpu.mem_read(n+0x318,48))
    link=Driver('honor_oem_glink')
    for method,op,blob in [('set_prop',3,model),('update_config',0,data)]:
        link.cpu.mem_write(n,blob)
        assert link.run('hihonor_oem_glink_oem_'+method,op,n,len(blob))==0
    assert [len(m) for m in link.messages]==[532,8020]
    return link.messages

if __name__=='__main__':
    if not __debug__:
        raise SystemExit('Assertions required')
    import battery
    for actual,expected in zip(battery.verify_qbg(),replay()):
        assert actual==expected, 'HES .117 OEM message mismatch'
    print('HES .117 ARM64 replay matched all 532 model and 8020 QBG message bytes')
