"""Check the linked D243 event-enable and EP0 call sites. No device access."""
import hashlib
import struct
import json
from pathlib import Path
import sys
import capstone
from unicorn import UC_HOOK_CODE, Uc, UC_ARCH_ARM64, UC_MODE_ARM
from unicorn import arm64_const as arm
sys.path.insert(0,'upstream/kits/XnuPrelink')
from kc_image import Image

work=Path('private/d243-work')
data=(work/'kernel.macho').read_bytes()
assert hashlib.sha256(data).hexdigest()==json.loads((work/'kernel.json').read_text())['candidate_sha256']
kc=Image(data)
x=Image(data,kc.entries['com.apple.driver.AppleUSBXDCI'][1])
k=Image(data,kc.entries['com.apple.kernel'][1])
xs,ks=x.symbols(),k.symbols()
md=capstone.Cs(capstone.CS_ARCH_ARM64,capstone.CS_MODE_ARM)

def symbol(names,name):
    addr,=[a for a,group in names.items() if name in group]
    return addr

def check(pc,expected,img=x):
    ins,=md.disasm(img.read(pc,4),pc)
    actual=(ins.mnemonic+' '+ins.op_str).strip()
    assert actual==expected,(hex(pc),actual,expected)

def pointer(img,addr):
    return 0xfffffff007004000+(int.from_bytes(img.read(addr,8),'little')&0xffffffff)

def method(slot,name):
    native=pointer(x,symbol(xs,'__ZTV12AppleUSBXDCI')+16+slot)
    assert '__ZN12AppleUSBXDCI'+name in xs[native]
    thunk=pointer(k,symbol(ks,'__ZTV12QcomDwc3Xdci')+16+slot)
    if slot in (0xb08,0xb20,0xb30,0xb38):
        wrapper='16opaque353_264454Ev' if slot==0xb08 else name
        assert thunk==symbol(ks,'__ZN12QcomDwc3Xdci'+wrapper)
        ops=list(md.disasm(k.read(thunk,min(a for a in ks if a>thunk)-thunk),thunk))
        assert any(i.mnemonic=='ldr' and f'#{slot+16:#x}]' in i.op_str for i in ops)
        assert any(i.mnemonic=='blraa' for i in ops)
    else:
        check(thunk+4,'b #'+hex(native),k)
    return native

enable=symbol(xs,'__ZN24AppleUSBXDCIEventHandler6enableEv')
assert pointer(x,symbol(xs,'__ZTV24AppleUSBXDCIEventHandler')+16+0x158)==enable
init=symbol(xs,'__ZN12AppleUSBXDCI20initDeviceControllerEv')
# Verify setting DCTL.RunStop and checking DSTS.DevCtrlHlt before enabling events.
setbits=method(0xb50,'12setBitsInRegEjjjj')
for i,op in enumerate(['lsl w8, w4, w2','ldr x9, [x0, #0x450]','ldr w10, [x9, w1, uxtw]',
                       'bic w10, w10, w3','orr w8, w10, w8','str w8, [x9, w1, uxtw]','ret']):
    check(setbits+4+i*4,op)
for offset,op in [(0xd80,'mov x17, #0xb50'),(0xd90,'mov w1, #0x704'),
                  (0xd94,'mov w2, #0x1f'),(0xd98,'mov w3, #-0x80000000'),
                  (0xd9c,'mov w4, #1'),(0xda4,'blraa x8, x16'),
                  (0xe44,'mov x17, #0xb30'),(0xe54,'mov w1, #0x70c'),
                  (0xe5c,'blraa x8, x16'),(0xe60,'tbnz w0, #0x16, #'+hex(init+0xec8)),
                  (0xe68,'mov w22, #4'),(0xe84,'mov x17, #0x158'),(0xe94,'blraa x8, x16'),
                  (0xea0,'b.ne #'+hex(init+0xe6c)),(0xeac,'mov x17, #0xb08'),(0xec0,'blraa x8, x16')]:
    check(init+offset,op)
for offset,op in [(0x184,'blraa x9, x17'),(0x190,'lsl w8, w8, #4'),
                  (0x1bc,'ldr x16, [x16, #0xb48]'),(0x1c0,'add w1, w8, #0x408'),
                  (0x1c4,'mov w2, #0x7fffffff'),(0x1ec,'braa x16, x17')]:
    check(enable+offset,op)
mask=method(0xb48,'6andRegEjj')
for i,op in enumerate(['ldr x8, [x0, #0x450]','ldr w9, [x8, w1, uxtw]',
                       'and w9, w9, w2','str w9, [x8, w1, uxtw]','ret']):
    check(mask+4+i*4,op)
ep=method(0xb08,'11startEp0OutEv')
cmd=method(0xb20,'19sendEndpointCommandEijtbbjjj')
for reg,op in [(method(0xb30,'7readRegEj'),'ldr w0'),(method(0xb38,'8writeRegEjj'),'str w2')]:
    check(reg+4,'ldr x8, [x0, #0x450]')
    check(reg+8,op+', [x8, w1, uxtw]')
    check(reg+12,'ret')
check(ep+0x5f8,'mov x17, #0xb20')
for i,value in enumerate([0,6,0,1,0]):
    check(ep+0x60c+4*i,f'mov w{i+1}, #{value}')
check(ep+0x624,'blraa x8, x16')
for offset,op in [(0x48,'mov x25, x5'),(0x4c,'mov x22, x4'),(0x60,'mov x20, x2'),
                  (0x8c,'mov w8, #0x80c'),(0xa0,'mov x17, #0xb30'),
                  (0xb8,'blraa x9, x16'),(0xbc,'tbnz w0, #0xa, #'+hex(cmd+0x3b0)),
                  (0xd0,'mov x17, #0xb38'),(0xec,'blraa x9, x16'),
                  (0x118,'ldr x10, [x16, #0xb38]'),(0x130,'blraa x10, x17'),
                  (0x158,'ldr x9, [x16, #0xb38]'),(0x174,'blraa x9, x17'),
                  (0x1dc,'mov x17, #0xb38'),
                  (0xc4,'mov w8, #0x808'),(0xf4,'mov w8, #0x804'),(0x15c,'orr w1, w21, #0x800'),
                  (0x1cc,'dmb ish'),(0x1d0,'mov w27, #0x80c'),(0x1f0,'mov x2, x25'),
                  (0x1f8,'blraa x8, x16'),(0x1fc,'dmb ish'),(0x238,'cbz w22, #'+hex(cmd+0x38c)),
                  (0x240,'mov w0, #0x1f4'),(0x244,'mov w1, #0x4240'),(0x248,'movk w1, #0xf, lsl #16'),
                  (0x25c,'mov x17, #0xb30'),(0x268,'orr w1, w21, w27'),(0x274,'blraa x8, x16'),
                  (0x278,'tbz w0, #0xa, #'+hex(cmd+0x2a8)),(0x250,'mov w22, #0x64'),(0x27c,'mov w0, #0xa'),(0x2a0,'mov w0, #1')]:
    check(cmd+offset,op)

for offset,name in [(0x24c,'_clock_interval_to_deadline'),(0x280,'_IODelay'),
                    (0x290,'_mach_absolute_time'),(0x2a4,'_IOSleep')]:
    call,=md.disasm(x.read(cmd+offset,4),cmd+offset)
    assert call.mnemonic=='bl'
    stub=int(call.op_str[1:],16)
    page,add=list(md.disasm(x.read(stub,8),stub))
    assert (page.mnemonic,add.mnemonic)==('adrp','add')
    addr=sum(int(i.op_str.split('#')[-1],16) for i in (page,add))
    assert name in ks[pointer(x,addr)]

# Test the native argument gate before the separate command-packing replay.
for wait,ioc in ((0,0),(1,0),(0,1),(1,1)):
    cpu=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    cpu.mem_map(0x1000,0x2000)
    cpu.mem_write(0x1000,x.read(cmd,0x390))
    cpu.reg_write(arm.UC_ARM64_REG_SP,0x2000)
    cpu.reg_write(arm.UC_ARM64_REG_X1,0)
    cpu.reg_write(arm.UC_ARM64_REG_X4,wait)
    cpu.reg_write(arm.UC_ARM64_REG_X5,ioc)
    cpu.emu_start(0x102c,0x1058,count=11)
    assert cpu.reg_read(arm.UC_ARM64_REG_PC)==(0x1390 if wait and ioc else 0x1058)
    if wait and ioc:
        assert cpu.reg_read(arm.UC_ARM64_REG_X0)==0xe00002c2
print('Linked EP0 argument gate: wait + IOC rejected before register access')

# Execute only the command packing instructions, with zero parameter and EP0 OUT.
for ioc in (0,1):
    cpu=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    cpu.mem_map(0x1000,0x2000)
    cpu.mem_write(0x1000,x.read(cmd,0x200))
    cpu.reg_write(arm.UC_ARM64_REG_SP,0x2000)
    cpu.reg_write(arm.UC_ARM64_REG_X20,6)
    cpu.reg_write(arm.UC_ARM64_REG_X25,ioc)
    cpu.emu_start(0x1178,0x11cc,count=50)
    assert cpu.reg_read(arm.UC_ARM64_REG_X25)==(0x406|(ioc<<8))
print('D243 linked XDCI: RunStop, halt check, clear INTMASK, EP0 OUT command 0406, deadline 500 ms, 100 x 10 us then 1 ms sleeps')

# Exercise the linked startEp0Out decision blocks with logging off. Stop at
# the call boundaries, supplying only the pool and DMA results under test.

prepare=symbol(xs,'__ZN20AppleUSBXDCITRBBlock18prepareControlTRBsE19AppleUSBXDCITRBTypeP21IOUSBDeviceDMACommandyy')
check(ep+0x5c4,'bl #'+hex(prepare))
check(ep+0xa8,'bl #'+hex(symbol(xs,'__ZN19AppleUSBXDCITRBPool11getTRBBlockEb')))
check(init+0xec4,'b #'+hex(init+0xf20))
check(init+0xf20,'mov w20, #0')
check(init+0xd5c,'mov x0, x20')
check(prepare+0x80,'blraa x9, x16')
check(prepare+0x84,'cbz w0, #'+hex(prepare+0x104))
check(prepare+0xf4,'mov x9, #0')

def ep_path(state, endpoint=True, active=255, pool=True, length=8, error=False):
    u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    u.mem_map(0x1000,0x10000)
    u.mem_write(0x1000,x.read(ep,0x1000))
    u.mem_write(0x3000,x.read(prepare,0x1d4))
    controller,endpoint_obj,control,block,trb,mirror=0x4000,0x7000,0x8000,0x9000,0xa000,0xb000
    def ptr(a,v):
        u.mem_write(a,struct.pack('<Q',v))
    ptr(controller+0x478,endpoint_obj if endpoint else 0)
    ptr(controller+0x1e8,control)
    ptr(block+0x18,trb)
    ptr(block+0x30,mirror)
    u.mem_write(endpoint_obj+0x1a,bytes([active]))
    u.mem_write(control+12,struct.pack('<I',state))
    X=arm.UC_ARM64_REG_X0
    u.reg_write(X,controller)
    u.reg_write(arm.UC_ARM64_REG_SP,0xf000)
    outcomes={0x1a0c:'early',0x16b0:'data',0x1870:'status',0x1d10:'skip',
              0x1668:'short',0x15d0:'address_lookup'}
    def step(cpu,pc,size,data):
        if pc in outcomes:
            cpu.emu_stop()
        elif pc==0x10a8:
            cpu.reg_write(X,block if pool else 0)
            cpu.reg_write(arm.UC_ARM64_REG_PC,0x10ac)
        elif pc==0x15c4:
            assert [cpu.reg_read(X+i) for i in (0,1,3,4)]==[block,2,0,8]
            # Enter the native post-DMA path with a synthetic segment.
            sp=cpu.reg_read(arm.UC_ARM64_REG_SP)-0x70
            cpu.reg_write(arm.UC_ARM64_REG_SP,sp)
            for i,v in ((19,block),(20,2),(22,8)):
                cpu.reg_write(X+i,v)
            ptr(sp+0x20,0x400000)
            ptr(sp+0x28,length)
            cpu.reg_write(X,int(error))
            cpu.reg_write(arm.UC_ARM64_REG_PC,0x3084)
        elif pc==0x3158:
            cpu.reg_write(arm.UC_ARM64_REG_SP,cpu.reg_read(arm.UC_ARM64_REG_SP)+0x70)
            cpu.reg_write(arm.UC_ARM64_REG_PC,0x15c8)
    u.hook_add(UC_HOOK_CODE,step)
    u.emu_start(0x1008,0x11000,count=500)
    result=outcomes[u.reg_read(arm.UC_ARM64_REG_PC)]
    if result=='address_lookup' or (result=='short' and not error):
        assert u.mem_read(trb,16)==struct.pack('<QII',0x400000,min(length,8),0xc23)
    else:
        assert u.mem_read(trb,16)==bytes(16)
    return result

for state in (*range(16),0xffffffff):
    want=('address_lookup' if state in (1,2,9) else 'data' if state in (5,6)
          else 'status' if state in (3,8) else 'skip')
    assert ep_path(state)==want,state
for cfg in (dict(endpoint=False),dict(active=0),dict(active=254),dict(pool=False)):
    assert ep_path(1,**cfg)=='early'
for length in (0,1,7,8,9,4096):
    assert ep_path(1,length=length)==('short' if length<8 else 'address_lookup')
assert ep_path(1,error=True)=='short'
print('D243 28 EP0 branches passed: SETUP states 1/2/9, TRB 0C23, short DMA rejected before address lookup')

family=Image(data,kc.entries['com.apple.iokit.IOUSBDeviceFamily'][1])
fs=family.symbols()
request='__ZN25IOUSBDeviceControlRequest'
setup=symbol(fs,request+'25initWithControllerOptionsEP21IOUSBDeviceControlleriij')
reset=symbol(fs,request+'5resetEv')
for fn,load,store,base in [(setup,0x1c,0x2c,'x0'),(reset,0x368,0x36c,'x19')]:
    check(fn+load,'mov w8, #1',family)
    check(fn+store,f'str w8, [{base}, #0xc]',family)
check(ep+0xb4,'ldr x8, [x19, #0x1e8]')
check(ep+0xb8,'ldr w24, [x8, #0xc]')
print('Control request init and reset state stores match SETUP state 1')

# Track the EP0 buffer independently of the event handler's DMA buffer.
def import_target(img,pc):
    call,=md.disasm(img.read(pc,4),pc)
    assert call.mnemonic=='bl'
    stub=int(call.op_str[1:],16)
    page,add=md.disasm(img.read(stub,8),stub)
    assert (page.mnemonic,add.mnemonic)==('adrp','add')
    return pointer(img,sum(int(i.op_str.split('#')[-1],16) for i in (page,add)))

start=symbol(xs,'__ZN12AppleUSBXDCI5startEP9IOService')
for off,op in [(0x30c,'mov w21, #1'),(0x374,'lsl w8, w21, w8'),(0x37c,'mov w0, #0x11'),
               (0x380,'mov w2, #0x40'),(0x388,'str x0, [x19, #0x598]'),
               (0x38c,'cbz x0, #'+hex(start+0x76c))]:
    check(start+off,op)
assert import_target(x,start+0x384)==symbol(ks,'__ZN24IOBufferMemoryDescriptor11withOptionsEjmm')
activate=symbol(xs,'__ZN12AppleUSBXDCI16activateEndpointEiiii33tIOUSBDeviceInterfacePipeProperty')
for off,op in [(0x6cc,'mov x17, #0xab0'),(0x6e4,'str x0, [x19, #0x5a0]'),
               (0x6e8,'cbz x0, #'+hex(activate+0xb4c)),(0x6f4,'ldr x27, [x19, #0x598]'),
               (0x708,'mov x17, #0x1f0'),(0x720,'mov x4, x0'),(0x74c,'ldr x9, [x16, #0x238]'),
               (0x75c,'mov w2, #1'),(0x760,'mov w3, #0'),(0x764,'mov w5, #0'),
               (0x770,'blraa x9, x17'),(0x774,'cbz w0, #'+hex(activate+0x7b0))]:
    check(activate+off,op)
get=symbol(fs,'__ZN21IOUSBDeviceController13getDMACommandEv')
assert pointer(x,symbol(xs,'__ZTV12AppleUSBXDCI')+16+0xab0)==get
check(pointer(k,symbol(ks,'__ZTV12QcomDwc3Xdci')+16+0xab0)+4,'b #'+hex(get),k)
controller=symbol(fs,'__ZN21IOUSBDeviceController5startEP9IOService')
check(controller+0x20,'mov x20, x1',family)
check(controller+0x474,'mov x0, x20',family)
assert import_target(family,controller+0x478)==symbol(ks,'__ZN8IOMapper19copyMapperForDeviceEP9IOService')
check(controller+0x47c,'str x0, [x19, #0x3f0]',family)
check(get+0x5c,'cbnz x0, #'+hex(get+0x1f4),family)
check(get+0x60,'ldr x6, [x19, #0x3f0]',family)
check(get+0x78,'mov w1, #0x40',family)
page,load=md.disasm(family.read(get+0x64,8),get+0x64)
assert page.mnemonic=='adrp' and load.mnemonic=='ldr'
got=int(page.op_str.split('#')[1],16)+int(load.op_str.split('#')[1].rstrip(']'),16)
output=symbol(ks,'__ZN12IODMACommand12OutputHost64EPS_NS_9Segment64EPvj')
assert pointer(family,got)==output
dma=symbol(fs,'__ZTV21IOUSBDeviceDMACommand')+16
assert pointer(family,dma+0x238)==symbol(fs,'__ZN21IOUSBDeviceDMACommand19setMemoryDescriptorEPK18IOMemoryDescriptorbjyb')
segment=symbol(ks,'__ZN12IODMACommand15genIOVMSegmentsEPyPvPj')
assert pointer(family,dma+0x178)==segment
assert pointer(k,symbol(ks,'__ZTV12IODMACommand')+16+0x178)==segment
check(ep+0x5b0,'ldr x2, [x19, #0x5a0]')
check(prepare+0x60,'mov x17, #0x178')
event=symbol(xs,'__ZN24AppleUSBXDCIEventHandler13initRegistersEv')
check(event+0x160,'ldr x9, [x16, #0x178]')
check(event+0x178,'blraa x9, x17')
anchor,=[p+0x1c4 for p,group in xs.items() if any(t.startswith('__ZN24AppleUSBXDCIEventHandler18initWithParametersE') and '.cold' not in t for t in group)]
for offset,ins in [(0x4c,'sub w9, w0, #0x1c, lsl #12'),(0x50,'sub w9, w9, #0xcb8'),
                   (0x54,'cmp w8, w9'),(0xac,'add w9, w0, #0x778'),
                   (0x184,'mov w0, #0x11'),(0x6c,'mov w0, #0x10'),(0x70,'mov w1, #0xce01')]:
    check(segment+offset,ins,k)
assert event+0x178-anchor==0x778
assert prepare+0x80-anchor==-0x1cb18
assert symbol(xs,'__ZN20AppleUSBXDCITRBBlock14getTRBPhysAddrEv')+0x6c-anchor==-0x1ccb8
print('CE DMA filters: event +0x778 and TRB -0x1ccb8')

# Feed actual OutputHost64 segment bytes to the native descriptor writer.
# This supplies synthetic bus addresses and does not invoke a real mapper.
for address in (0x400000,0x100400000):
    for size in (0,1,7,8,9,4096):
        u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
        u.mem_map(0x1000,0x6000)
        u.mem_write(0x1000,k.read(output,0x14))
        u.mem_write(0x2000,x.read(prepare,0x1d4))
        u.mem_write(0x4018,struct.pack('<Q',0x5000))
        u.mem_write(0x4030,struct.pack('<Q',0x6000))
        u.reg_write(arm.UC_ARM64_REG_SP,0x3000)
        for i,val in [(1,address),(2,size),(3,0x3020),(4,0),(19,0x4000),(20,2),(22,8)]:
            u.reg_write(arm.UC_ARM64_REG_X0+i,val)
        u.emu_start(0x1004,0x1010,count=4)
        assert u.reg_read(arm.UC_ARM64_REG_X0)==1
        assert u.mem_read(0x3020,16)==struct.pack('<QQ',address,size)
        u.emu_start(0x2104,0x2158,count=32)
        assert u.mem_read(0x5000,16)==struct.pack('<QII',address,min(size,8),0xc23)
        assert u.reg_read(arm.UC_ARM64_REG_X0)==min(size,8)
print('CD 12 synthetic host64 -> SETUP TRB cases passed, including above 4 GiB')

# The second segment request describes the TRB itself, not its payload.
lookup=symbol(xs,'__ZN20AppleUSBXDCITRBBlock14getTRBPhysAddrEv')
check(ep+0x5d4,'bl #'+hex(lookup))
check(lookup+0x28,'ldr x0, [x0, #0x28]')
check(lookup+0x54,'ldr x9, [x16, #0x178]')
check(lookup+0x6c,'blraa x9, x17')
assert lookup+0x6c-anchor not in (0x778,-0x1cb18)
for rc in (0,0xe00002bd):
    for addr in (0x401020,0x100401020):
        u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
        u.mem_map(0x1000,0x2000)
        u.mem_write(0x1000,x.read(lookup+0x70,12))
        u.mem_write(0x100c,x.read(ep+0x5d8,8))
        u.mem_write(0x2000,struct.pack('<Q',addr))
        u.reg_write(arm.UC_ARM64_REG_SP,0x2000)
        u.reg_write(arm.UC_ARM64_REG_X0,rc)
        u.emu_start(0x1000,0x1014,count=5)
        expected=0 if rc else addr
        assert u.reg_read(arm.UC_ARM64_REG_X7)==expected
        assert u.reg_read(arm.UC_ARM64_REG_X6)==expected>>32
print('TRB address lookup',hex(lookup+0x6c-anchor),'4 cases: error selects zero before command argument setup')

# The D2 synthetic failure takes the error path, not successful submission.
check(ep+0x62c,'cbz w0, #'+hex(ep+0x788))
check(ep+0x9dc,'mov x17, #0xa08')
check(ep+0x9fc,'blraa x8, x16')
family=Image(data,kc.entries['com.apple.iokit.IOUSBDeviceFamily'][1])
exception=pointer(x,symbol(xs,'__ZTV12AppleUSBXDCI')+16+0xa08)
assert '__ZN21IOUSBDeviceController17hardwareExceptionEiPKc' in family.symbols()[exception]
check(ep+0xa08,'bl #'+hex(symbol(xs,'__ZN19AppleUSBXDCITRBPool14returnTRBBlockEP20AppleUSBXDCITRBBlock')))
print('D2 native EP0 error path: hardwareException before returnTRBBlock')

# D2 showed 25. Identify the conditional native command-gate call behind it.
did=pointer(x,symbol(xs,'__ZTV12AppleUSBXDCI')+0x850)
did_name='__ZN21IOUSBDeviceController21powerStateDidChangeToEmmP9IOService'
assert did_name in family.symbols()[did]
check(did+4,'cmp x3, x0',family)
check(did+8,'b.ne #'+hex(did+0x94),family)
call,=md.disasm(family.read(did+0x84,4),did+0x84)
assert call.mnemonic=='bl'
stub=int(call.op_str[1:],16)
page,add=list(md.disasm(family.read(stub,8),stub))
assert (page.mnemonic,add.mnemonic)==('adrp','add')
gate=pointer(family,sum(int(i.op_str.split('#')[-1],16) for i in (page,add)))
assert '__ZN13IOCommandGate14runActionBlockEU13block_pointerFivE' in ks[gate]
print('D2 powerStateDidChangeTo: device == this calls IOCommandGate::runActionBlock')
block=symbol(family.symbols(),'__'+did_name+'_block_invoke')
check(did+0x78,'str x2, [sp, #0x28]',family)
check(block+0x4c,'ldr x8, [x20, #0x28]',family)
check(block+0x50,'cbnz x8, #'+hex(block+0x94),family)
check(block+0x80,'blraa x8, x16',family)
print('D3 nonzero power level skips the later +80 virtual call inside the native block')

# Identify the error logger. Do not infer a reset from the method name.
log_call,=md.disasm(family.read(exception+0xe8,4),exception+0xe8)
assert log_call.mnemonic=='bl'
log_stub=int(log_call.op_str[1:],16)
page,add=md.disasm(family.read(log_stub,8),log_stub)
assert (page.mnemonic,add.mnemonic)==('adrp','add')
logger=pointer(family,sum(int(i.op_str.split('#')[-1],16) for i in (page,add)))
assert '__os_log_internal' in ks[logger]
check(exception+0xec,'ldr w8, [x19, #0x1f4]',family)
check(exception+0xf0,'tbnz w8, #0x1f, #'+hex(exception+0x10c),family)
check(exception+0x108,'retab',family)
print('D6 native hardwareException logger and conditional return verified')

# D8: an EP0 OUT type 7 event does not complete a SETUP data TRB.
dispatch=symbol(xs,'__ZN12AppleUSBXDCI21processEndpointEventsEv')
out_event=method(0xb10,'19ep0OutEventOccurredEN7USBXDCI22tAppleUSBXDCIEventTypeE')
for offset,ins in [(0x64,'ubfx w2, w8, #6, #4'),(0x6c,'ubfx w9, w8, #1, #5'),
                   (0x70,'cmp w9, #1'),(0x74,'b.eq #'+hex(dispatch+0xac)),
                   (0x78,'cbnz w9, #'+hex(dispatch+0xdc)),(0x8c,'mov x17, #0xb10'),
                   (0x9c,'mov x1, x2'),(0xa4,'blraa x8, x16')]:
    check(dispatch+offset,ins)
for offset,ins in [(0x24,'mov x20, x1'),(0x1cc,'cmp w20, #7'),
                   (0x1d0,'b.eq #'+hex(out_event+0x774)),(0x78c,'retab')]:
    check(out_event+offset,ins)
for offset,ins in [(0x790,'bl #'+hex(symbol(xs,'__ZN20AppleUSBXDCIEndpoint13pushActiveTRBEP20AppleUSBXDCITRBBlock'))),
                   (0x7ac,'mov w1, #0x80c'),(0x7b4,'blraa x8, x16'),
                   (0x7b8,'ubfx w8, w0, #0x10, #7'),(0x7bc,'strb w8, [x22, #0x1a]')]:
    check(ep+offset,ins)
check(cmd+0x38c,'mov w0, #0')
# Run the original conditional branch in isolation with the event type in W20.
for typ in range(16):
    u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    u.mem_map(0x1000,0x1000)
    u.mem_write(0x1000,x.read(out_event+0x1cc,8))
    u.reg_write(arm.UC_ARM64_REG_X20,typ)
    u.emu_start(0x1000,0x1ffc,count=2)
    assert u.reg_read(arm.UC_ARM64_REG_PC)==(0x1000+0x774-0x1cc if typ==7 else 0x1008)
print('D8 EP0 event dispatch, 16 type branches, early type 7 return and resource index read verified')

# Replay actual wait branches with synthetic time and register reads. Skip
# authenticated virtual dispatch only, preserving each call's return site.
def wait_trace(busy,expired=False,status=0,values=None):
    u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    u.mem_map(0x1000,0x6000)
    u.mem_write(0x1000,x.read(cmd,0x500))
    X=arm.UC_ARM64_REG_X0
    PC=arm.UC_ARM64_REG_PC
    u.reg_write(arm.UC_ARM64_REG_SP,0x2000)
    u.reg_write(X+19,0x3000)
    u.reg_write(X+20,6)
    u.reg_write(X+22,1)
    log=[]
    def step(cpu,pc,size,data):
        off=pc-0x1000
        reads={0x254:0x278,0x2a8:0x2cc,0x2d0:0x2f4,0x2f8:0x31c}
        if off in reads:
            v=values[log.count('read')] if values is not None else ((status<<12)|(0x400 if log.count('read')<busy else 0))
            cpu.reg_write(X,0x350006|v)
            log.append('read')
            cpu.reg_write(PC,0x1000+reads[off])
            return
        if off==0x24c:
            assert (cpu.reg_read(X),cpu.reg_read(X+1))==(500,1000000)
            cpu.mem_write(cpu.reg_read(X+2),struct.pack('<Q',500))
        elif off==0x280:
            assert cpu.reg_read(X)==10
            log.append('delay')
        elif off==0x290:
            cpu.reg_write(X,500 if expired else 1)
            log.append('clock')
        elif off==0x2a4:
            assert cpu.reg_read(X)==1
            log.append('sleep')
        else:
            return
        cpu.reg_write(PC,pc+4)
    u.hook_add(UC_HOOK_CODE,step)
    u.emu_start(0x1238,0x1390,count=5000)
    assert u.reg_read(PC)==0x1390
    return u.reg_read(X),log

for busy in (0,2,99,100,101,102):
    early=['read','delay']*min(busy,100)
    if busy<100:
        early.append('read')
    late=['read','clock','sleep']*max(0,busy-100)
    assert wait_trace(busy)==(0,early+late+['read']*3)
assert wait_trace(1000,True)==(0xe00002d6,['read','delay']*100+['read','clock','read'])
for index in range(256):
    u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    u.mem_map(0x1000,0x2000)
    u.mem_write(0x1000,x.read(ep+0x7b8,8))
    u.reg_write(arm.UC_ARM64_REG_X0,(index<<16)|6)
    u.reg_write(arm.UC_ARM64_REG_X22,0x2000)
    u.emu_start(0x1000,0x1008,count=2)
    assert u.mem_read(0x201a,1)[0]==index&127
print('XDCI 6 wait traces, busy deadline and 256 resource bytes verified')

# D9 defers all post-write stripes until readReg has obtained the value.
if any(v in data for v in (b'D243 D9\0',b'D243 DA\0',b'D243 DB\0',b'D243 DC\0')):
    for method_name in ('7readRegEj','8writeRegEjj'):
        start=symbol(ks,'__ZN12QcomDwc3Xdci'+method_name)
        end=min(addr for addr in ks if addr>start)
        ops=list(md.disasm(k.read(start,end-start),start))
        native_call,=[i.address for i in ops if i.mnemonic=='blraa']
        draws=[i.address for i in ops if i.mnemonic in ('b','bl')
               and i.op_str=='#'+hex(symbol(ks,'_hes_progress243'))]
        if method_name=='8writeRegEjj':
            assert len(draws)==1 and draws[0]<native_call,draws
        else:
            assert len(draws)>=2 and min(draws)>native_call,draws
            assert any(i.mnemonic=='mov' and i.op_str=='w0, #2' for i in ops)
    print('D9+ linked write wrapper has only the pre-write stripe, read stripes follow native read')

if b'D243 DC\0' in data:
    read=symbol(ks,'__ZN12QcomDwc3Xdci7readRegEj')
    progress=symbol(ks,'_hes_progress243')
    for off,op in [(0xa8,'and w20, w0, #0x400'),(0xac,'ubfx w1, w0, #0xa, #1'),
                   (0xb4,'mov w0, #2'),(0xb8,'bl #'+hex(progress)),
                   (0xc0,'cbnz w20, #'+hex(read+0xf8)),(0xc4,'b #'+hex(read+0xd0)),
                   (0xd0,'mov w8, #7'),(0xd4,'mov w9, #6'),(0xd8,'casal w9, w8, [x19]'),
                   (0xe8,'mov w0, #3'),(0xf0,'bl #'+hex(progress))]:
        check(read+off,op,k)
    print('DC first poll bit 10 passed to stage 2, idle path attempts stage 3 on same read')

if b'D243 DD\0' in data or b'D243 DE\0' in data:
    for name in ('7readRegEj','8writeRegEjj','19sendEndpointCommandEijtbbjjj'):
        start=symbol(ks,'__ZN12QcomDwc3Xdci'+name)
        end=min(addr for addr in ks if addr>start)
        ops=list(md.disasm(k.read(start,end-start),start))
        calls=[i.address for i in ops if i.mnemonic=='blraa']
        stripes=[i.address for i in ops if i.mnemonic in ('b','bl')
                 and i.op_str=='#'+hex(symbol(ks,'_hes_progress243'))]
        if name.startswith('19send'):
            assert calls and len(stripes)>=3 and min(stripes)>min(calls),(calls,stripes)
        else:
            assert len(calls)==1 and not stripes,(name,calls,stripes)
            assert not any(i.mnemonic=='bl' for i in ops)
    print('DD native read and write wrappers have no direct calls or progress draws')

# Resource lifetime: compare the two independent native entry gates.
stop_out=symbol(xs,'__ZN12AppleUSBXDCI10stopEp0OutEv')
for entry,off,base,reg,skip in [(ep,0x2c,22,8,0xa0),(stop_out,0x34,20,3,0x554)]:
    check(entry+off,f'ldrb w{reg}, [x{base}, #0x1a]')
    check(entry+off+4,f'cmp w{reg}, #0xff')
    check(entry+off+8,'b.eq #'+hex(entry+skip))
    cpu=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    cpu.mem_map(0x1000,0x3000)
    cpu.mem_write(0x1000,x.read(entry+off,12))
    cpu.reg_write(arm.UC_ARM64_REG_X0+base,0x3000)
    for byte in range(256):
        cpu.mem_write(0x301a,bytes([byte]))
        cpu.emu_start(0x1000,0x2000,count=3)
        assert cpu.reg_read(arm.UC_ARM64_REG_PC)==(0x1000+skip-off if byte==255 else 0x100c)
        assert cpu.reg_read(arm.UC_ARM64_REG_X0+reg)==byte
check(stop_out+0x70,'mov w2, #8')
check(stop_out+0x74,'mov w4, #0')
check(stop_out+0x78,'mov w5, #1')
check(out_event+0x1dc,'cmp w20, #1')
check(out_event+0x1e8,'bl #'+hex(symbol(xs,'__ZN20AppleUSBXDCIEndpoint12popActiveTRBEv')))
check(out_event+0x1ec,'cbz x0, #'+hex(out_event+0x44c))
check(out_event+0x1f4,'mov w8, #0xff')
check(out_event+0x1f8,'strb w8, [x22, #0x1a]')
print('EP0 OUT start/stop gates: 512 cases, FF sentinel and type 1 post-pop release verified')
# CMDACT clear and a successful command are separate outcomes.
for status in range(16):
    rc,trace=wait_trace(0,status=status)
    expected={0:0,1:0xe00002be,2:0xe00002c9}.get(status,0xe00002bc)
    assert rc==expected and trace==['read']*4,(status,hex(rc),trace)
print('EP0 OUT idle with 16 status nibbles: 0 success, 1 E00002BE, 2 E00002C9, 3-F E00002BC')

# Vary each read independently on the first-idle path.
for pos in range(4):
    for status in range(1,16):
        values=[0]*4
        values[pos]=status<<12
        rc,trace=wait_trace(0,values=values)
        assert (rc!=0)==(pos==3) and len(trace)==4
assert wait_trace(0,values=[0,0x400,0,0,0])==(0,['read','read','clock','sleep','read','read','read'])
assert wait_trace(0,values=[0,0,0x400])==(0xe00002d6,['read']*3)
assert wait_trace(0,values=[0,0,0,0x400])==(0,['read']*4)
print('DE first idle: busy on second read sleeps, third times out, fourth selects status (60 changes)')
