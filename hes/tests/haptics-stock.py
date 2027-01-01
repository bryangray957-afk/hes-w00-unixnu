"""Replay the board's .117 AW motor controls. All I2C traffic ends in local hooks."""
from hashlib import sha256
from pathlib import Path
import subprocess
import sys
from elftools.elf.elffile import ELFFile
import unicorn as u
from unicorn import arm64_const as a

root = Path(__file__).resolve().parents[2]
driver = root/'private/hes-android/stock-117/tree/vendor_dlkm/lib/modules/aw_haptic_hv_double.ko'
assert sha256(driver.read_bytes()).hexdigest() == '07c604331d97972b28e76541f59eeaea7e51fc154b41d04ee2b8f3da032ff6aa'
elf = ELFFile(driver.open('rb'))
symbols = elf.get_section_by_name('.symtab')
names = {'parse_dt','play_go','get_glb_state','ram_init','set_pwm','set_gain','set_wav_seq',
         'set_wav_loop','misc_para_init','bst_mode_config','play_mode'}
funcs = {x.name:x for x in symbols.iter_symbols()
         if x.name.startswith(('aw8693x_', 'aw8693xs_')) and x.name.split('_',1)[1] in names}
assert len(funcs) == 2*len(names)
base, strings, obj, end = 0x100000, 0x140000, 0x150000, 0x160000
m = u.Uc(u.UC_ARCH_ARM64,u.UC_MODE_ARM)
m.mem_map(base,0x70000)
m.mem_write(base,elf.get_section_by_name('.text').data())
m.mem_write(strings,elf.get_section_by_name('.rodata.str1.1').data())
calls = {}
for r in elf.get_section_by_name('.rela.text').iter_relocations():
    off = r['r_offset']
    if not any(s['st_value'] <= off < s['st_value']+s['st_size'] for s in funcs.values()):
        continue
    target = symbols.get_symbol(r['r_info_sym'])
    pc,kind = base+off,r['r_info_type']
    if kind == 283:  # BL
        calls[pc] = target.name
        op = 0xd503201f
    else:
        assert elf.get_section(target['st_shndx']).name == '.rodata.str1.1'
        dest = strings+target['st_value']+r['r_addend']
        op = int.from_bytes(m.mem_read(pc,4),'little')
        if kind == 275:
            page = (dest>>12)-(pc>>12)
            op = (op & 0x9f00001f) | ((page&3)<<29) | ((page>>2)<<5)
        elif kind == 277:
            op = (op & ~(4095<<10)) | ((dest&4095)<<10)
        else:
            raise AssertionError((off,kind))
    m.mem_write(pc,op.to_bytes(4,'little'))

events = []
def intercept(machine,pc,size,data):
    name = calls[pc]
    reg,value,number = [m.reg_read(x) for x in (a.UC_ARM64_REG_X1,a.UC_ARM64_REG_X2,a.UC_ARM64_REG_X3)]
    if name == 'of_property_read_variable_u8_array':
        assert value == obj+0x4d7 and number == 1
        key = bytes(m.mem_read(reg,48)).split(b'\0')[0]
        events.append(('u8',key.decode()))
        m.emu_stop()
        return
    if name == 'haptic_hv_i2c_write_bits':
        events.append(('bits',reg,value&255,number&255))
    elif name in ('haptic_hv_i2c_reads','haptic_hv_i2c_writes'):
        assert 1 <= number <= 16 and obj <= value < end-number
        if name.endswith('reads'):
            m.mem_write(value,bytes([7 if reg==0x3f else 0])*number)
            events.append(('read',reg,number))
        else:
            events.append(('write',reg,*m.mem_read(value,number)))
    else:
        assert name in ('_printk','usleep_range_state'),name
    m.reg_write(a.UC_ARM64_REG_X0,0)
for pc in calls:
    m.hook_add(u.UC_HOOK_CODE,intercept,begin=pc,end=pc)

def run(chip,func,arg=0,second=0,by=0,addr=0x5a):
    name = chip+'_'+func
    entry = base+funcs[name]['st_value']
    m.mem_write(obj,bytes(0x10000))
    # Stock client and optional configuration pointers. Only the bus address
    # is consumed by the stock driver before the 0x46 gain selection.
    m.mem_write(obj+0x2b8,(obj+0x3000).to_bytes(8,'little'))
    m.mem_write(obj+0x3002,bytes([addr]))
    m.mem_write(obj+0x690,(obj+0x4000).to_bytes(8,'little'))
    # The two .117 nodes agree on the low UVLO selector, no smart
    # loop, 8 ms brake and gain 2. Exercise the complete factory routine.
    m.mem_write(obj+0x4dc,bytes([8,2]))
    if func == 'parse_dt':
        arg,second = obj,obj+0x5000
    m.mem_write(obj+0x4d7,bytes([by]))
    for r,v in [(a.UC_ARM64_REG_SP,obj+0xf000),(a.UC_ARM64_REG_SP_EL0,obj+0x2000),
                (a.UC_ARM64_REG_LR,end),(a.UC_ARM64_REG_X0,obj),
                (a.UC_ARM64_REG_X1,arg),(a.UC_ARM64_REG_X2,second)]:
        m.reg_write(r,v)
    events.clear()
    m.emu_start(entry,end,count=3000)
    if func != 'parse_dt':
        assert m.reg_read(a.UC_ARM64_REG_PC) == end,name
    return list(events)

# Compare the exact two sides of the HES board. Replay the .117 register
# masks over the same nonzero warm state as haptics.cpp. The mobile driver
# uses boost in one-shot mode. HES requests the stock non-boost selection
# separately and never changes the boost voltage or output protection.
rows = subprocess.check_output([sys.argv[1],'--stock'],text=True).splitlines()
assert len(rows) == 2
for side,row in enumerate(rows):
    addr,*actual = map(int,row.split())
    assert addr == 0x5a+side
    node = '/soc/qcom,qupv3_4_geni_se@1ac0000/i2c@1a8c000/haptic_hv_'+('l' if side else 'r')+f'@{addr:02X}'
    chip = 'aw8693x'
    prop = chip+'_gain_bypass'
    assert run(chip,'parse_dt') == [('u8',prop)]
    for dt in ('live.dtb','running.dtb'):
        value = subprocess.check_output(['fdtget','-tbx',root/'private'/dt,node,prop],text=True)
        assert value.strip() == '1'
        for suffix,expected in [('cont_brk_time','8'),('cont_brk_gain','2'),('cont_smart_loop','0'),('uvlo_vol_default','0')]:
            assert subprocess.check_output(['fdtget','-tbx',root/'private'/dt,node,chip+'_'+suffix],text=True).strip()==expected
    init = run(chip,'misc_para_init',by=1,addr=addr)
    selection = next(e for e in init if e[:2]==('bits',0x46))
    assert selection == ('bits',0x46,0xfe,1)
    assert ('bits',0x46,0xfe,0) in run(chip,'misc_para_init',by=0,addr=addr)
    assert run(chip,'get_glb_state') == [('read',0x3f,1)]
    # The standalone player has no external RCK. The stock PWM and gain
    # setters preserve EN_DLL. Start the stock side with DLL already off
    # and require the C++ side to clear the inherited DLL bit itself.
    regs = {0x46:0xe8,0x45:0x20,0x12:0xf5,6:0x20}
    commands = [e for e in init if e[0]!='read']
    for fn,args in (('set_pwm',(1,)),('ram_init',(1,)),('ram_init',(0,)),
                    ('play_mode',(0,)),('set_wav_seq',(0,1)),('set_wav_seq',(1,0)),
                    ('set_wav_loop',(0,0)),('play_mode',(1,)),('bst_mode_config',(0,)),
                    ('set_gain',(64,)),('play_go',(1,))):
        ops = run(chip,fn,*args)
        assert ops
        commands.extend(ops)
    for op,reg,*data in commands:
        if op == 'bits':
            keep,bits = data
            regs[reg] = (regs.get(reg,0) & keep) | bits
        else:
            assert op == 'write' and len(data) in (1,2)
            for i,value in enumerate(data):regs[reg+i]=value
    want = [regs[i] for i in (0x46,0x45,0x0a,0x0b,0x12,8,6,0x4c,7,9,0x47,0x18,0x1c,0x21,0x48,0x4a,0x4b,0x4d,0x56,0x5e,0x6f,0x70,0x72,0x77,0x7d)]
    assert actual == want,(side,actual,want)
    assert actual[0]==0x89 and not (regs[6]&32) and regs[7]==64 and regs[9]==1
print('HES .117 dual AW8693x: full misc init, DT, trim relock, clock, RAM, one-shot, bypass, GO and state read verified')
