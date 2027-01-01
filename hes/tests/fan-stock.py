"""Replay HES .117 LPG's pwm_apply and its actual register writes without hardware."""
from pathlib import Path
from hashlib import sha256
from elftools.elf.elffile import ELFFile
import unicorn as u
from unicorn import arm64_const as a
import struct
root=Path(__file__).resolve().parents[2]
fw=root/'private/hes-android/stock-117/tree/vendor_dlkm/lib/modules'
driver=fw/'leds-qcom-lpg.ko'
assert sha256(driver.read_bytes()).hexdigest()=='6a83222f385b1b416219c9266e28efddfe2a1d31d635f656767fc9efb375911d'
e=ELFFile(driver.open('rb'))
sec=e.get_section_by_name
ro=sec('.rodata').data()
assert struct.unpack_from('<4I',ro,0xbfc)==(0,0xeb00,0,0)
assert struct.unpack_from('<I',ro,0xc18)==(4,)
base=0x100000
m=u.Uc(u.UC_ARCH_ARM64,u.UC_MODE_ARM)
m.mem_map(base,0x60000)
def put(loc,fmt,*values):
    m.mem_write(loc,struct.pack('<'+fmt,*values))
m.mem_write(base,sec('.text').data())
areas={}
for i,name in enumerate(('.rodata','.rodata.cst8','.rodata.cst16','.rodata.cst32')):
    areas[name]=base+0x10000*(i+1)
    m.mem_write(areas[name],sec(name).data())
calls={}
for r in sec('.rela.text').iter_relocations():
    off=r['r_offset']
    if not (0x13f0<=off<0x1b8c or 0x253c<=off<0x2920):continue
    s=sec('.symtab').get_symbol(r['r_info_sym'])
    op=r['r_info_type']
    pc=base+off
    if op==283:
        calls[pc]=s.name
        put(pc,'I',0xd503201f)
        continue
    dest=areas[e.get_section(s['st_shndx']).name]+s['st_value']+r['r_addend']
    raw=int.from_bytes(m.mem_read(pc,4),'little')
    if op==275:
        page=(dest>>12)-(pc>>12)
        put(pc,'I',raw&0x9f00001f|(page&3)<<29|(page>>2)<<5)
    elif op==277:
        put(pc,'I',raw&~(4095<<10)|(dest&4095)<<10)
    else:raise ValueError((off,op))
obj=base+0x50000
end=base+0x5000
writes=[]
def intercept(m,pc,size,_):
    cmd=calls[pc]
    r,v,n=[m.reg_read(reg) for reg in (a.UC_ARM64_REG_X1,a.UC_ARM64_REG_X2,a.UC_ARM64_REG_X3)]
    if cmd in ('regmap_read','regmap_bulk_read'):
        off=r-0xeb00
        if cmd=='regmap_bulk_read':
            assert off==0x44 and n==2
            put(v,'H',25)
        else:put(v,'I',{0x41:3,0x42:0x22,0x46:control}[off])
        reads.append(off)
    elif cmd=='regmap_write':writes.append((r,v))
    elif cmd=='regmap_bulk_write':
        assert n==2
        writes.append((r,int.from_bytes(m.mem_read(v,n),'little')))
    elif cmd=='regmap_update_bits_base':
        if v:writes.append((r,v,n))
    else:assert cmd in ('mutex_lock','mutex_unlock'),cmd
    m.reg_write(a.UC_ARM64_REG_X0,0)
for pc in calls:m.hook_add(u.UC_HOOK_CODE,intercept,begin=pc,end=pc)
def replay(subtype,pct):
    m.mem_write(obj,bytes(0x10000))
    chip,device,req,lpg,arr=[obj+i*256 for i in range(5)]
    channel=arr+3*0x68
    put(chip+0x98,'Q',lpg)
    put(device+0x10,'I',3)
    put(req,'QQIB',40000,pct*400,0,int(pct>0))
    put(lpg+0x80,'I',0xef00)
    put(lpg+0x90,'Q',arr)
    put(channel,'QIIII',lpg,0xeb00,0,0,subtype)
    for reg,x in [(a.UC_ARM64_REG_SP,obj+0xf000),(a.UC_ARM64_REG_SP_EL0,obj+0x2000),
                  (a.UC_ARM64_REG_LR,end),(a.UC_ARM64_REG_X0,chip),
                  (a.UC_ARM64_REG_X1,device),(a.UC_ARM64_REG_X2,req)]:m.reg_write(reg,x)
    writes.clear()
    m.emu_start(base+0x253c,end,count=100000)
    assert m.reg_read(a.UC_ARM64_REG_PC)==end and m.reg_read(a.UC_ARM64_REG_X0)==0
    return [(p-0xeb00,*values) for p,*values in writes]
import subprocess,sys
rows=subprocess.check_output([sys.argv[1],'--stock'],text=True).splitlines()
seen=set()
for row in rows:
    st,duty,*t=row.split()
    key=(int(st),int(duty))
    assert key not in seen
    seen.add(key)
    actual=[tuple(map(int,item.split('='))) for item in t]
    want=[]
    for reg,*args in replay(*key):
        if reg==0x43:
            assert args[0]==32
            want.append((reg,args[1]))
        else:want.append((reg,*args))
    assert actual==want,(key,actual,want)
assert seen=={(st,pct) for st in (2,11,12,17) for pct in (0,*range(20,101))}
print('HES stock ARM64 lpg_pwm_apply matched on 328 PWM sequences at 25 kHz')

# Check what the original get_state actually considers enabled, independent
# of the values written by apply(). No access to physical PWM registers.
assert sec('.symtab').get_symbol_by_name('lpg_pwm_get_state')[0]['st_value']==0x271c
for control in range(256):
    m.mem_write(obj,bytes(0x10000))
    chip,device,state,lpg,arr=[obj+i*256 for i in range(5)]
    put(chip+0x98,'Q',lpg)
    put(device+0x10,'I',3)
    put(lpg+0x90,'Q',arr)
    put(arr+3*0x68,'QIIII',lpg,0xeb00,0,0,11)
    for reg,x in [(a.UC_ARM64_REG_SP,obj+0xf000),(a.UC_ARM64_REG_SP_EL0,obj+0x2000),
                  (a.UC_ARM64_REG_LR,end),(a.UC_ARM64_REG_X0,chip),
                  (a.UC_ARM64_REG_X1,device),(a.UC_ARM64_REG_X2,state)]:m.reg_write(reg,x)
    reads=[]
    m.emu_start(base+0x271c,end,count=10000)
    assert m.reg_read(a.UC_ARM64_REG_PC)==end and m.reg_read(a.UC_ARM64_REG_X0)==0
    assert reads==[0x41,0x42,0x44,0x46],reads
    period,duty,polarity,on=struct.unpack('<QQIB',m.mem_read(state,21))
    assert period>0 and 0<duty<period and not polarity and on==control>>7,(control,period,duty,polarity,on)
print('HES .117 PWM-only 0x0b get_state: all 256 control bytes, 0xa4/0x80 enabled and 0x24/0 disabled')

# Execute the actual APID selection block, with synthetic .117 MMIO
# responses. Only the stock winner with AP write permission is usable.
arb=root/'private/hes-android/stock-117/tree/vendor_boot_a/lib/modules/spmi-pmic-arb.ko'
assert sha256(arb.read_bytes()).hexdigest()=='3d385b13bdbd2d3022fd345bcbb27a14d86b41a2f3805b7e171a8113361325b7'
with arb.open('rb') as handle:
    driver=ELFFile(handle)
    assert driver.get_section_by_name('.symtab').get_symbol_by_name('pmic_arb_init_apid_v8')[0]['st_value']==0x18cc
    code=driver.get_section_by_name('.text').data()
cpu=u.Uc(u.UC_ARCH_ARM64,u.UC_MODE_ARM)
cpu.mem_map(base,0x40000)
cpu.mem_write(base,code)
bus,ctrl,table,info=[base+i for i in (0x10000,0x11000,0x12000,0x18000)]
cpu.mem_write(bus+0x88,struct.pack('<Q',table))
cpu.mem_write(bus+0x98,struct.pack('<Q',info))
cpu.mem_write(ctrl+0x31,b'\0')  # AP EE
cpu.reg_write(a.UC_ARM64_REG_X19,bus)
cpu.reg_write(a.UC_ARM64_REG_X22,ctrl)
ppid=0x190
def choose(start,bits):
    cpu.mem_write(table+2*ppid,b'\0\0')
    for i in range(3):
        ix=start+5+11*i
        cpu.reg_write(a.UC_ARM64_REG_X0,0xc0|((bits>>(3*i))&7))
        cpu.reg_write(a.UC_ARM64_REG_X20,ix)
        cpu.reg_write(a.UC_ARM64_REG_X21,ppid|(((bits>>(2*i))&1)<<31))
        cpu.reg_write(a.UC_ARM64_REG_X24,info+4*ix+3)
        cpu.emu_start(base+0x1a64,base+0x19e4,count=45)
        assert cpu.reg_read(a.UC_ARM64_REG_PC)==base+0x19e4
    entry=struct.unpack('<H',cpu.mem_read(table+2*ppid,2))[0]
    assert entry&0x8000
    apid=entry&0x7fff
    return apid if not cpu.mem_read(info+4*apid+2,1)[0] else 0xffffffff

rows=subprocess.check_output([sys.argv[1],'--owners'],text=True).splitlines()
assert len(rows)==1024
for row in rows:
    start,bits,apid=map(int,row.split())
    assert apid==choose(start,bits),(start,bits,apid)
print('HES .117 APID write owner matches both buses across 1024 duplicate and foreign routes')
