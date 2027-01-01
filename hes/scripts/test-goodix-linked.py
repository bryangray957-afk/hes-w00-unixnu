"""Replay the linked ARM64 Goodix driver with simulated kernel services and SPI."""
from pathlib import Path
import re
import struct
import subprocess
import sys

from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_UNMAPPED
from unicorn.arm64_const import (UC_ARM64_REG_SP, UC_ARM64_REG_LR, UC_ARM64_REG_PC,
                                 UC_ARM64_REG_X0, UC_CPU_ARM64_MAX)

if not __debug__:
    raise SystemExit('requires assertions')
sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'upstream/kits/XnuPrelink'))
from kc_image import Image

kernel = Path(sys.argv[1])
image = Image(kernel.read_bytes())
nm = subprocess.check_output(['xcrun','nm',kernel], text=True)
symbols = {name:int(a,16) for a,name in re.findall(r'(?m)^([0-9a-f]+) [SsTtDdBb] (\S+)$',nm)}
mask = (1 << 44)-1
high = symbols['_hes_goodix_irq'] & ~mask
cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)


def fault(uc,access,p,size,value,unused):
    page = p & ~4095
    assert 0x100000000 <= page <= mask, (hex(p), hex(uc.reg_read(UC_ARM64_REG_PC)))
    uc.mem_map(page,4096)
    uc.mem_write(page,image.read(high|page,4096))
    return True


cpu.hook_add(UC_HOOK_MEM_UNMAPPED,fault)
# Quiet-start builds keep four per-electrode peaks per matrix after the
# regular tracking fields. Keep the fake SPI object outside the full panel.
panel,spi,stop,stack = 0x2000000,0x2010000,0x2011000,0x2030000
cpu.mem_map(panel,stack-panel)
published,requests = [],[]
delays=[]
paired_afe=b'MARK THP AFE PAIRED\0' in image.data
stabilized=paired_afe or b'MARK THP CMR TWO SCANS\0' in image.data
# The paired build places two 72-channel references and their counters
# before the mutual matrix. The first field of the bus is unchanged.
threshold_offset=0x81e0 if paired_afe else (0x7f84 if stabilized else 0x7aac)
has_start='_hes_goodix_start_frames' in symbols
has_checksum_retry=b'MARK THP CHECKSUM RECOVERED\0' in image.data
x = UC_ARM64_REG_X0


def stub(uc,pc,size,name):
    args = [uc.reg_read(x+i) for i in range(5)]
    rc = 0
    if name=='_geni_spi_transfer':
        dev,tx,rx,n,keep = args
        assert dev==spi and keep==0 and 8<n<=8200
        addr,data,rc = requests.pop(0)
        if addr<0:
            command=b'\xf0'+struct.pack('>I',-addr)+data
            assert n==21 and uc.mem_read(tx,n)==command
            uc.mem_write(rx,bytes(n))
        else:
            command = b'\xf1'+struct.pack('>I',addr)+b'\xff'*(n-5)
            assert uc.mem_read(tx,n)==command and len(data)==n-8
            uc.mem_write(rx,b'\x55'*8+data)
    elif name=='_hes_goodix_sleep':
        delays.append(args[0])
    elif name=='_hes_touch_frame':
        ptr,n = args[:2]
        assert n<=10
        published.append(list(struct.iter_unpack('<III',uc.mem_read(ptr,n*12))))
        rc = 1
    else:
        assert name=='_hes_touch_cancel'
        published.append(None)
    uc.reg_write(x,rc&0xffffffff)
    uc.reg_write(UC_ARM64_REG_PC,uc.reg_read(UC_ARM64_REG_LR))


for name in ('_hes_touch_cancel','_hes_touch_frame','_geni_spi_transfer')+(('_hes_goodix_sleep',) if has_start else ()):
    addr=symbols[name]&mask
    cpu.hook_add(UC_HOOK_CODE,stub,name,begin=addr,end=addr)


def invoke(name,*args):
    for i,v in enumerate((panel,*args)):
        cpu.reg_write(x+i,v)
    cpu.reg_write(UC_ARM64_REG_SP,stack)
    cpu.reg_write(UC_ARM64_REG_LR,stop)
    cpu.emu_start(symbols[name]&mask,stop,count=400000)
    assert cpu.reg_read(UC_ARM64_REG_PC)==stop and cpu.reg_read(UC_ARM64_REG_SP)==stack
    assert not requests
    return cpu.reg_read(x)&0xffffffff


def startup():
    """Exercise the real desktop gate, stopping before any hardware access."""
    def stage():
        return int.from_bytes(cpu.mem_read(symbols['_hes_touch_stage']&mask,4),'little')

    def put(name,value):
        cpu.mem_write(symbols[name]&mask,struct.pack('<I',value))

    starts, waits, exits = [], [], []
    def service(uc,pc,size,name):
        rc=0
        if name=='_kernel_thread_start':
            assert stage()==2
            starts.append(uc.reg_read(x)&mask)
            # Fail the first creation. A fresh boot below takes the success path.
            rc=5 if len(starts)==1 else 0
            if not rc:
                uc.mem_write(uc.reg_read(x+2),struct.pack('<Q',panel))
        elif name=='_thread_deallocate':
            assert uc.reg_read(x)==panel
        elif name=='_IOSleep':
            assert uc.reg_read(x)==100 and len(waits)<2
            waits.append(stage())
            if len(waits)==1:
                put('_hes_gui_events',0x3004)  # Display milestones and Finder.
            else:
                put('_hes_ws_submit_ok',1)
        elif name=='_OSKextLoadKextWithIdentifier':
            assert stage()==5
            rc=5  # Simulated IOHIDFamily load failure.
        elif name=='_thread_terminate':
            exits.append(stage())
        uc.reg_write(x,rc)
        uc.reg_write(UC_ARM64_REG_PC,uc.reg_read(UC_ARM64_REG_LR))

    for name in ('_kernel_thread_start','_thread_deallocate','_hes_record','_IOSleep',
                 '_OSKextLoadKextWithIdentifier','_current_thread','_thread_terminate'):
        addr=symbols[name]&mask
        cpu.hook_add(UC_HOOK_CODE,service,name,begin=addr,end=addr)
    assert image.read(symbols['_hes_touch_stage'],4)==struct.pack('<I',1)
    invoke('_hes_touch_boot')
    invoke('_hes_touch_boot')
    assert len(starts)==1 and stage()==0x82
    put('__ZZ14hes_touch_bootE7started',0)
    put('_hes_touch_stage',1)
    invoke('_hes_touch_boot')
    assert len(starts)==2 and stage()==2
    worker='__ZN12_GLOBAL__N_16workerEPvi'
    assert starts[1]==symbols[worker]&mask
    invoke(worker,0)
    assert waits==[3,4] and exits==[0x85], (waits,exits)
    print('Linked FB: worker creation failure, single start, desktop/submit waits and HID failure OK')


def matrix(on,overflow=False,delta=900,lines=None,offset=0):
    values = [3000+offset]*(44*28)
    if overflow:
        for row in range(0,33,3):
            for col in (2,3):
                values[col*44+row]+=900
    if on:
        for col in (16,17):
            values[col*44+21]+=delta
    frame = bytearray(28)+struct.pack('<1232H',*values)
    mutual_bytes=len(frame)-16
    if paired_afe:
        # Pair the type 10 matrix with a correctly sized type 20 block.
        # A two-node mutual peak requires corroboration from the self lines.
        if lines is None:
            lines=6 if on or overflow else 0
        frame+=struct.pack('<HH10x72H',158,20,*[3000+900*(k<lines) for k in range(72)])
    n = len(frame)+4
    struct.pack_into('<HH',frame,3,n,n)
    frame[10] = 2 if paired_afe else 1
    struct.pack_into('<HHH',frame,14,sum(frame[:14]),mutual_bytes,10)
    return bytes(frame)+struct.pack('<I',sum(v for v, in struct.iter_unpack('<H',frame)))


def layout():
    return struct.unpack('<II',cpu.mem_read(panel+8,8))


def start_frames(variant,frame,v2):
    cmd=0x10274 if variant==2 else 0x10174
    body=bytearray(122)
    struct.pack_into('<IH',body,0,cmd,16)
    struct.pack_into('<IH',body,24,frame,16)
    if v2:
        info=bytearray(12)
        info[3]=2
        info+=struct.pack('<I4B',(0x14<<20)|8,28,44,0,0)
        info+=struct.pack('<I',(0x78<<20)|32)+body[:24]+bytes(4)
        info+=struct.pack('<I',(0xa0<<20)|28)+body[24:48]
    else:
        info=bytearray(32)
        info[3]=1
        info[28:30]=bytes([28,44])
        info+=bytes([2,1,0,2,0,1,3,0,0,0,1,4,0])+body
    struct.pack_into('<H',info,0,len(info)+2)
    info=bytes(info)+struct.pack('<H',sum(info))
    out=spi+0x800
    before=layout()
    for valid in (False,True):
        delays.clear()
        for _ in range(1 if valid else 3):
            requests.extend([(0x10070,info[:2],0),(0x10070,info if valid else info[:-1]+b'\xff',0)])
        if valid:
            for op,val in ((0xb5,1),(0xa5,0),(0x90,1)):
                data=bytes([0,0,8,op,val,0,0,0,8+op+val])+bytes(7)
                requests.extend([(-cmd,data,0),(cmd,b'\0\x80'+data[2:],0)])
        assert invoke('_hes_goodix_start_frames',out)==int(valid)
        assert layout()==before
        assert struct.unpack('<4I',cpu.mem_read(out,16))==((8,0x90,0x80,2 if v2 else 1) if valid else (3,0,0,0))
        assert delays==([1,200,1,1,10] if valid else [20,20])


# HES LP64 offsets. The actual command bytes and reported points must agree.
cpu.mem_write(spi+0x6c,struct.pack('<4I',8,9600000,0,0))
for variant,address,initial in ((0,0x1058c,4500),(2,0x10474,4096)):
    cpu.mem_write(panel,bytes(spi-panel))
    cpu.mem_write(panel+threshold_offset,struct.pack('<IB',500,1))
    assert invoke('__ZN3hes6Goodix9configureEP8geni_spi',spi)==1
    assert layout()==(0x1058c,4500)
    version=bytearray(range(26))
    version[6]=variant
    version=bytes(version)+struct.pack('<H',sum(version))
    for record,rc,result in ((bytes(28),0,3),(b'\xff'*28,0,4),(version[:-1]+b'\x80',0,5),
                             (version,-7,0),(version,0,2 if variant==2 else 1)):
        requests.append((0x10014,record,rc))
        assert invoke('__ZN3hes6Goodix8identifyEv')==result
        assert layout()==((address,initial) if result in (1,2) else (0x1058c,4500))
        if has_start and result not in (1,2):
            assert not invoke('_hes_goodix_start_frames',spi+0x800)
    if has_start:
        for v2 in (False,True):
            start_frames(variant,address,v2)
    quiet,contact=matrix(False),matrix(True)
    for blob,result in ((bytes(32),1),(quiet[:32],3)):
        requests.append((address,blob,0))
        assert invoke('__ZN3hes6Goodix5probeEv')==result
    assert layout()==(address,len(quiet))
    for frame in [quiet]*8+[contact,quiet]:
        requests.append((address,frame,0))
        assert invoke('_hes_goodix_irq')==1
    assert published==[[]]*8+[[(0,17*23040//28,43*36864//88)],[]],published
    if has_checksum_retry:
        requests.extend(((address,quiet[:-4]+bytes(4),0),(address,contact,0)))
        assert invoke('_hes_goodix_irq')==1 and not requests
        assert len(published)==11 and published[-1]==published[8]
    for bad,reason in ((bytes(len(quiet)),1),(quiet[:-4]+bytes(4),7)):
        requested=layout()[1]
        requests.append((address,bad.ljust(requested,b'\0'),0))
        if reason==7 and has_checksum_retry:requests.append(requests[-1])
        assert not invoke('_hes_goodix_irq') and published[-1] is None
        assert struct.unpack('<I',cpu.mem_read(panel+threshold_offset+0x34,4))==(reason,)
        assert layout()==(address,initial)
    if stabilized:
        cpu.mem_write(panel+threshold_offset+0x3d,bytes([1]))
        published.clear()
        confirm=3 if paired_afe else 2
        if paired_afe:
            for frame in [quiet]*8+[matrix(True,lines=0)]*4+[matrix(False,lines=6)]*4:
                requests.append((address,frame.ljust(layout()[1],b'\0'),0))
                assert invoke('_hes_goodix_irq')==1
            assert published==[[]]*16,published
            published.clear()
        for frame in [quiet]*8+[contact,quiet]+[contact]*confirm+[quiet,contact,quiet,quiet]:
            requests.append((address,frame.ljust(layout()[1],b'\0'),0))
            assert invoke('_hes_goodix_irq')==1
        point=[(0,17*23040//28,43*36864//88)]
        assert published==[[]]*(9+confirm)+[point]*4+[[]],published
        if '_hes_touch_stability' in symbols:
            def scan(frame):
                requests.append((address,frame,0))
                assert invoke('_hes_goodix_irq')==1
                return published[-1]
            for _ in range(10):
                assert scan(contact)==[] and scan(quiet)==[]
            for _ in range(4):
                assert scan(contact)==[]
            assert scan(quiet)==[]
            for _ in range(4):
                assert scan(contact)==[]
            assert scan(contact)==point and scan(quiet)==point and scan(quiet)==[]
            for _ in range(32):
                assert scan(quiet)==[]
            for _ in range(confirm-1):
                assert scan(contact)==[]
            assert scan(contact)==point and scan(quiet)==point and scan(quiet)==[]
            counters=struct.unpack('<7I',cpu.mem_read(symbols['_hes_touch_stability']&mask,28))
            assert all(counters),counters
            print(f'Linked Goodix {address:#x}: transient burst rejected, five scans then {confirm}, counters={counters}')
        if b'MARK THP SKIP SINGLE OVERFLOW\0' in image.data:
            published.clear()
            noise=matrix(False,overflow=True)
            for frame,ok in [(contact,1)]*confirm+[(noise,1),(contact,1),(noise,1),(noise,0)]:
                requests.append((address,frame,0))
                assert invoke('_hes_goodix_irq')==ok
            assert published==[[]]*(confirm-1)+[point,point,None],published
            print(f'Linked Goodix {address:#x}: isolated overflow skipped, ID retained, repeated overflow cancelled')
        if '_hes_touch_quiet' in symbols:
            published.clear()
            cpu.mem_write(panel,bytes(spi-panel))
            cpu.mem_write(panel+threshold_offset,struct.pack('<IB',500,1))
            cpu.mem_write(panel+threshold_offset+0x20,b'\1')  # autoSensitivity
            cpu.mem_write(panel+threshold_offset+0x3d,b'\1')  # stabilize
            assert invoke('__ZN3hes6Goodix9configureEP8geni_spi',spi)==1
            requests.append((0x10014,version,0))
            assert invoke('__ZN3hes6Goodix8identifyEv')==(2 if variant==2 else 1)
            def trained_scan(frame):
                requests.append((address,frame.ljust(layout()[1],b'\0'),0))
                assert invoke('_hes_goodix_irq')==1
                return published[-1]
            stats=symbols['_hes_touch_quiet']&mask
            before=struct.unpack('<7I',cpu.mem_read(stats,28))
            for frame in [quiet]*8+[contact]*258:
                assert trained_scan(frame)==[]
            stronger=matrix(True,delta=1600 if paired_afe else 1250)
            for _ in range(confirm-1):
                assert trained_scan(stronger)==[]
            assert trained_scan(stronger)==point
            assert trained_scan(contact)==point and trained_scan(quiet)==[]
            after=struct.unpack('<7I',cpu.mem_read(stats,28))
            diff=tuple(y-x for x,y in zip(before,after))
            assert diff==(256,4+confirm,3+confirm,3,confirm,0,0),diff
            print(f'Linked Goodix {address:#x}: quiet start, same-site press and lift, D5 delta={diff}')
            if paired_afe and b'MARK DPU TAP ' in image.data:
                assert b'RESUME\0' in image.data and b'GATE\0' in image.data
                # A common step between the raw palm and drift thresholds
                # used to reject every subsequent scan, even after release.
                empty=matrix(False,offset=1500)
                finger=matrix(True,delta=1600,offset=1500)
                for _ in range(24):
                    assert trained_scan(empty)==[]
                for _ in range(confirm-1):
                    assert trained_scan(finger)==[]
                assert trained_scan(finger)==point
                assert trained_scan(empty)==point and trained_scan(empty)==[]
                recovered=struct.unpack('<7I',cpu.mem_read(stats,28))
                assert recovered[0]==after[0] and recovered[1]>after[1] and recovered[-1]==after[-1]
                print(f'Linked Goodix {address:#x}: common offset, preserved calibration, press and lift OK')
    published.clear()
if has_start:print('Linked Goodix AFE: four stock register/descriptor combinations, ACKs, delays and corrupt descriptor rejection OK')
print('Linked Goodix: two layouts, wire commands, version rejection, matrix warmup, contact and cancel OK')
if '_hes_touch_stage' in symbols and b'MARK THP DESKTOP WAIT SUBMIT\0' in image.data:
    startup()
