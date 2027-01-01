"""Check the compiled arm64e hooks, including timer reads on both sides of reset."""
from pathlib import Path
import re,subprocess,sys
obj=Path(sys.argv[1])/'display/usb/HesXdci.o'
code=subprocess.check_output(['xcrun','otool','-tvV',str(obj)],text=True)
assert '_hes_reset_photo243:' in code
reset=code.split('__ZN12QcomDwc3Xdci16opaque379_144478Ev:',1)[1].split('\n__',1)[0]
assert 'CNTFRQ_EL0' in reset
timer=r'\bmrs\s+x\d+,\s*CNTVCT_EL0\b'
ticks=list(re.finditer(timer,reset))
assert len(ticks)==2, 'missing native reset counter read'
bracket=reset[ticks[0].end():ticks[1].start()]
assert '#0xbe8]' in bracket and 'blraa' in bracket, 'reset outside measured interval'
assert len(re.findall(timer,code))>=3,'missing observer counter read'
print('D243 BB arm64e timer reads bracket the native reset and cover observation')

# Check those specific instruction offsets in the final prelinked kernel too.
sys.path.insert(0,'upstream/kits/XnuPrelink')
from kc_image import Image
data=(obj.parents[2]/'kernel.macho').read_bytes()
kc=Image(data)
native=Image(data,kc.entries['com.apple.kernel'][1])
symbols={name:addr for addr,group in native.symbols().items() for name in group}
raw=subprocess.check_output(['xcrun','otool','-t',str(obj)],text=True)
instructions={}
for line in raw.splitlines():
    if re.match(r'^[0-9a-f]{16}\s',line):
        base,*words=line.split()
        for i,insn in enumerate(words):
            instructions[int(base,16)+4*i]=int(insn,16).to_bytes(4,'little')
for name,n in [('__ZN12QcomDwc3Xdci16opaque379_144478Ev',2),('__ZL10observe232P9IOServicePVKj',1)]:
    body=code.split(name+':\n',1)[1].split('\n__',1)[0]
    base=int(body.split()[0],16)
    reads=[int(line.split()[0],16) for line in body.splitlines() if re.search(timer,line)]
    assert len(reads)==n
    for pc in reads:
        assert native.read(symbols[name]+pc-base,4)==instructions[pc],(name,pc)
print('D243 BB linked kernel contains both timer reads and the observer read')

# BC must link the new reader too, not a cached BB object.
assert '_hes_ss_arm243' in symbols
ss_name='__ZNK6hesusb5Ss2436sampleIPFvvEEEjPVKjT_'
ss=code.split(ss_name+':\n',1)[1].split('\n__',1)[0]
base=int(ss.split()[0],16)
for off in ('e00','e14','e40','e44'):
    reads=[int(line.split()[0],16) for line in ss.splitlines()
           if '\tldr\t' in line and '#0x'+off+']' in line]
    assert reads,off
    for pc in reads:
        assert native.read(symbols[ss_name]+pc-base,4)==instructions[pc],(ss_name,pc)
print('D243 BC linked kernel includes four SS PCS reads')

# Match BD's DWC3 capability and common PHY control loads by base and offset.
combo_name='__ZNK6hesusb5Ss2435comboIPFvvEEEjPVKjT_'
combo=code.split(combo_name+':\n',1)[1].split('\n__',1)[0]
base=int(combo.split()[0],16)
loads=[(int(pc,16),reg,int(off or '0',16)) for pc,reg,off in re.findall(
    r'(?m)^([0-9a-f]+)\s+ldr\s+w\d+, \[(x\d+)(?:, #0x([0-9a-f]+))?\]',combo)]
for offset in (0x14c,0xe00):
    pcs=[pc for pc,_,off in loads if off==offset]
    assert pcs,offset
    for pc in pcs:
        assert native.read(symbols[combo_name]+pc-base,4)==instructions[pc]
common=None
for i in range(len(loads)-3):
    group=loads[i:i+4]
    if len({reg for _,reg,_ in group})==1 and [off for _,_,off in group]==[0,4,8,0x1c]:
        common=group
        break
assert common,'missing BD USB3/DP register group'
for pc,_,_ in common:
    assert native.read(symbols[combo_name]+pc-base,4)==instructions[pc]
print('D243 BD linked kernel includes GHWPARAMS3, PCS reset and four USB3/DP control reads')

# BE is emitted by the display probe, not the native reset hook.
display=obj.parents[1]/'IcelandLegacyDisplayProbe.o'
assembly=subprocess.check_output(['xcrun','otool','-tvV',str(display)],text=True)
reason='__ZL12hesReason243PVj'
lines=assembly.split(reason+':\n',1)[1].split('\n__',1)[0].splitlines()
tag=next(i for i,l in enumerate(lines) if '#-0x42000000' in l or '#0xbe000000' in l)
assert any('lsl #12' in l for l in lines[tag-3:tag])
assert any(l.endswith(', #0x7') for l in lines[tag+1:tag+7])
raw_display=subprocess.check_output(['xcrun','otool','-t',str(display)],text=True)
display_bytes={}
for line in raw_display.splitlines():
    if re.match(r'^[0-9a-f]{16}\s',line):
        addr,*words=line.split()
        for i,value in enumerate(words):
            display_bytes[int(addr,16)+4*i]=int(value,16).to_bytes(4,'little')
for line in lines[tag-1:tag+4]:
    pc=int(line.split()[0],16)
    assert native.read(symbols[reason]+pc-int(lines[0].split()[0],16),4)==display_bytes[pc]
print('D243 BE linked kernel includes the stage-7 register change mask and preflight tag')

# Verify the two 11-entry tables as they occur in the final kernel, and
# prove that the two USB paths and the driver-side stock updater are linked.
import struct,tempfile
with tempfile.TemporaryDirectory() as tmp:
    exe=tmp+'/stock'
    subprocess.run(['xcrun','clang++','-std=c++17','hes/usb/test-stock243.cpp','-o',exe],check=True)
    packed={}
    for line in subprocess.check_output([exe,'--sequence'],text=True).splitlines():
        label,*fields=line.split()
        packed[label]=packed.get(label,b'')+struct.pack('<III',*(int(x,16) for x in fields))
for label,symbol in [('common','__ZN6hesusb8Stock2436commonE'),('post','__ZN6hesusb8Stock24310afterResetE')]:
    assert len(packed[label])==132
    assert native.read(symbols[symbol],132)==packed[label],symbol
assert b'D243 E2\0' in data and '_hes_checkpoint243' in symbols
assert '_hes_config_sample243' in symbols
assert any('8Stock2436updateE' in s for s in symbols)
assert any('8Stock2436sampleE' in s for s in symbols)
assert any('8Stock2439laneReadyE' in s for s in symbols)
print('D243 BF linked image contains the stock common and post-reset tables, guarded updater and label')

# Follow BL in the linked kernel. Object files contain external relocations.
def linked_calls(name,callee='_hes_checkpoint243',branch=0x94000000):
    addr=symbols[name]
    end=min(a for a in symbols.values() if a>addr)
    body=native.read(addr,end-addr)
    target=symbols[callee]
    n=0
    for off in range(0,len(body)-3,4):
        distance=target-addr-off
        if not -(1<<27)<=distance<(1<<27):continue
        insn=struct.unpack_from('<I',body,off)[0]
        if insn==(branch|((distance>>2)&0x3ffffff)):n+=1
    return n
for name,want in [('_hes_publish_dwc3',4),('_hes_attach_xdci',1),
                  ('__ZN12QcomDwc3Xdci5startEP9IOService',2),
                  ('__ZN12QcomDwc3Xdci16opaque379_144478Ev',5),(reason,4)]:
    assert linked_calls(name)>=want,name
print("D243 linked native calls verified in display, provider, child attach, start and reset")
assert linked_calls('_hes_publish_dwc3','__ZL20configureProvider243P9IOService')==1
assert any(linked_calls(name,'_hes_config_sample243') for name in symbols
           if name.startswith('__ZZL12hesReason243PVjENK') and name.endswith('clEj'))
print('C3 provider configuration and QR sample calls linked')
for name in ('_hes_attach_xdci','__ZL10observe232P9IOServicePVKj','__ZN12QcomDwc3Xdci16opaque379_144478Ev'):
    assert linked_calls(name,'_hes_live243')>0,name
print('C4 live values linked in provider publication, observation and post-reset')
for name,minimum in [('__ZL10observe232P9IOServicePVKj',6),
                     ('__ZN12QcomDwc3Xdci13setPowerStateEmP9IOService',2)]:
    assert linked_calls(name)>=minimum,(name,linked_calls(name))
print('C6 checkpoint calls linked in the power callback and 100 ms to 1 s observer')
for name,minimum in [('__ZN12HesUsbIrq24317registerInterruptEP9IOServiceiPvPFvS2_S2_S2_iES2_',2),
                     ('__ZN12HesUsbIrq24319unregisterInterruptEP9IOServicei',3),
                     ('__ZN12QcomDwc3Xdci21powerStateDidChangeToEmmP9IOService',1),
                     ('__ZN12QcomDwc3Xdci16opaque379_144478Ev',6),
                     ('__ZL10observe232P9IOServicePVKj',7)]:
    assert linked_calls(name)>=minimum,(name,linked_calls(name))
print('C7 linked checkpoints verified for IRQ registration, teardown, reset, sleep and power change')
unregister='__ZN12HesUsbIrq24319unregisterInterruptEP9IOServicei'
assert linked_calls(unregister,'_hes_live243')==2
ep0='__ZN12QcomDwc3Xdci16opaque353_264454Ev'
for method in ('7readRegEj','8writeRegEjj','19sendEndpointCommandEijtbbjjj'):
    wrapper='__ZN12QcomDwc3Xdci'+method
    draws=sum(linked_calls(wrapper,'_hes_live243',op) for op in (0x94000000,0x14000000))
    if method.startswith('19send'):
        assert draws>=5,draws
    else:
        assert draws==0,method
        assert sum(linked_calls(wrapper,'_hes_progress243',op) for op in (0x94000000,0x14000000))==0,method
assert linked_calls(unregister,'_hes_event_bits243')==1
print('D0 linked IRQ removal fields and EP0 observations')
assert linked_calls(reason,'_hes_dma_sink243')>=2
for sym in ('_hes_dma_live243','_hes_dma_record243','_hes_reg_mark243'):
    assert sym in symbols,sym
print('CA DMA display sink installation, shutdown and observation hooks linked')
# Pin the C9 call offsets used by the DMA observers to the packaged XDCI image.
xdci=Image(data,kc.entries['com.apple.driver.AppleUSBXDCI'][1])
names=xdci.symbols()
prefix='__ZN24AppleUSBXDCIEventHandler'
init='18initWithParametersEP12AppleUSBXDCI'
fn,=[a for a,group in names.items() if any(s.startswith(prefix+init) for s in group)]
for offset,opcode,owner in [(0,0xd73f0931,init),(0xb8,0x94000834,init),
    (0x15c,0x940007a7,init),(0x190,0xd73f0910,init),
    (0x710,0xd73f0910,'13initRegistersEv'),(0x778,0xd73f0931,'13initRegistersEv'),
    (0x1160,0xd73f0931,'6enableEv'),(0x119c,0xd73f0931,'6enableEv')]:
    call=fn+0x1c4+offset
    assert struct.unpack('<I',xdci.read(call,4))[0]==opcode,hex(offset)
    assert any(s.startswith(prefix+owner) for s in names[max(a for a in names if a<=call)])
print('CA XDCI removal anchor and seven relative DMA and event call sites match C9')
reg='__ZN12HesUsbIrq24317registerInterruptEP9IOServiceiPvPFvS2_S2_S2_iES2_'
assert linked_calls(reg,'_hes_live243')>=1
for name,minimum in [(reg,2),(unregister,1),('__ZL11dispatch243Pv',3),
                     ('__ZN12HesUsbIrq24315enableInterruptEP9IOServicei',2),
                     ('__ZN12HesUsbIrq24316disableInterruptEP9IOServicei',1)]:
    assert linked_calls(name,'_hes_irq_live243')>=minimum,name
print('CE control samples, re-registration snapshot and IRQ marks linked in registration, enable, dispatch and teardown')
fallback='__ZL14hesFallback243Pvi'
assert linked_calls(reason,'_kernel_thread_start')==1
assert linked_calls(reason,'_hes_publish_dwc3')==1
assert linked_calls(fallback,'_IOSleep')>=2
assert linked_calls(fallback,'_thread_terminate')==1
print('D1 fallback worker, sleep and exit linked')
assert linked_calls(reason,'_hes_live243')>=1
assert linked_calls(fallback,'_hes_live243')==5 and linked_calls(fallback,'_IOSleep')==4
assert linked_calls('__ZN12QcomDwc3Xdci21powerStateDidChangeToEmmP9IOService','_hes_live243')==2
print('D3 worker progress and first nonzero power callback entry/return linked')

# D4 delays the observer, leaving its internal sample times unchanged.
attach=symbols['_hes_attach_xdci']
limit=min(a for a in symbols.values() if a>attach)
def direct_calls(callee):
    return [pc for pc in range(attach,limit,4)
            if struct.unpack('<I',native.read(pc,4))[0]==
            (0x94000000|(((symbols[callee]-pc)>>2)&0x3ffffff))]

# Clang can duplicate the delay on the valid and absent mapping paths.
pauses=direct_calls('_IOSleep')
observations=direct_calls('__ZL10observe232P9IOServicePVKj')
assert pauses and observations and max(pauses)<min(observations)
for pause in pauses:
    assert struct.unpack('<I',native.read(pause-4,4))[0]==(0x52800000|(1400<<5))
print('D4 linked 1400 ms delay before observer verified',len(pauses))

observer='__ZL10observe232P9IOServicePVKj'
assert linked_calls(observer,'__ZN9IOService13getPowerStateEv')>=1
# inPlane is dispatched through the authenticated IORegistryEntry vtable.
slot=native.read(symbols['__ZTV12QcomDwc3Xdci']+16+0x368,8)
assert 0xfffffff007004000+int.from_bytes(slot[:4],'little')==symbols['__ZNK15IORegistryEntry7inPlaneEPK15IORegistryPlane']
assert int.from_bytes(slot[4:6],'little')==0xf021
power=symbols['__ZN9IOService13getPowerStateEv']
pc=next(a for a in range(symbols[observer],min(v for v in symbols.values() if v>symbols[observer]),4)
        if int.from_bytes(native.read(a,4),'little')==(0x94000000|(((power-a)>>2)&0x3ffffff)))
body=code.split(observer+':\n',1)[1].split('\n__',1)[0].splitlines()
obj_start=int(body[0].split()[0],16)+pc-symbols[observer]-32
sequence=[l for l in body if obj_start<=int(l.split()[0],16)<obj_start+24]
assert len(sequence)==6 and '#0x368' in sequence[0] and '#0xf021' in sequence[4] and 'blraa' in sequence[5]
assert native.read(pc-32,24)==b''.join(instructions[a] for a in range(obj_start,obj_start+24,4))
assert linked_calls(observer,'__ZN9IOService10makeUsableEv')==1
print('D6 active request and deferred EP0 reporting linked')
