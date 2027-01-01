"""Run the packed ARM64 MCQ queue and DMA range checks on synthetic jobs."""
from pathlib import Path
import re
import struct
import subprocess
import sys

from unicorn import (Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_UNMAPPED,
                     UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE)
from unicorn.arm64_const import (UC_ARM64_REG_SP, UC_ARM64_REG_LR, UC_ARM64_REG_PC,
                                UC_ARM64_REG_X0, UC_CPU_ARM64_MAX)

sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'upstream/kits/XnuPrelink'))
from kc_image import Image

if not __debug__:
    raise SystemExit('requires assertions')
kernel = Path(sys.argv[1])
image = Image(kernel.read_bytes())
nm = subprocess.check_output(['xcrun','nm','-n',kernel],text=True)
mask = (1<<44)-1
syms = {name:int(a,16) for a,name in re.findall(r'(?m)^([0-9a-f]+) [SsTtDdBb] (\S+)$',nm)}
high = syms['_hesWideClient'] & ~mask

def addr(prefix):
    val, = [x for k,x in syms.items() if k.startswith(prefix)]
    assert val & ~mask == high
    return val & mask

queue = addr('__ZL12hesQueueRead')
wait = addr('__ZL11hesWaitSlot')
release = addr('_hesWideRelease')
direct = addr('__ZNK6hesufs8CanoeMcq11directReady')
pool = addr('__ZL10dispatchIO')
cpu = Uc(UC_ARCH_ARM64,UC_MODE_ARM)
cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)

def load_page(uc,access,address,size,value,unused):
    page = address & ~4095
    assert page >= 0x100000000, hex(address)
    va=page|high
    try:
        data=image.read(va,4096)
    except ValueError:
        # Mach-O may omit the zero-filled tail of __DATA from the file.
        # Never synthesize pages outside that segment or over file bytes.
        seg,=[s for s in image.segments if s['name']=='__DATA' and
              s['va']<=va and va+4096<=s['va']+s['size']]
        stored=max(0,seg['va']+seg['filesize']-va)
        assert stored<4096
        data=(image.read(va,stored) if stored else b'')+bytes(4096-stored)
    assert len(data)==4096
    uc.mem_map(page,4096)
    uc.mem_write(page,data)
    return True

cpu.hook_add(UC_HOOK_MEM_UNMAPPED, load_page)
start, stack, exit_pc = 0x2000000, 0x2010000, 0x200f000
cpu.mem_map(start,stack-start)
has_data = '_hesDataPrepare' in syms
root_stage = '_hesRootAcquire' in syms
assert not (has_data and root_stage)
for page in range(pool & ~4095,pool+(12288 if has_data or root_stage else 8192),4096):
    load_page(cpu,None,page,None,None,None)
mcq = start+0x100
base, extra = 0xbf580000, 0x110000000
cpu.mem_write(mcq, struct.pack('<I4xQ',10,extra))

# HES LP64 layout. Check the initial data in the actual image before use.
root_fields = struct.calcsize('<6I3Q')
job_size = root_fields + (8 if has_data or root_stage else 0)
jobs = pool+8+16*232
fifo = jobs+64*job_size
# DataCommand (48 bytes) and completion status (4) per MCQ tag.
extra_tags=64*(48+4) if has_data else 0
head, size, gate, worker = fifo+256, fifo+260, fifo+272+extra_tags, fifo+280+extra_tags
assert root_fields==48 and cpu.mem_read(pool,4)==struct.pack('<I',16)
assert all(cpu.mem_read(jobs+n*job_size+12,4)==struct.pack('<I',64) for n in range(64))
assert not any(cpu.mem_read(head,40))
cpu.mem_write(pool,struct.pack('<I',64))
cpu.mem_write(gate,struct.pack('<QQ',start+8,start+16))
calls=[]
locked=False
complete=None

def standin(uc,pc,size,name):
    global locked
    calls.append(name)
    arg=uc.reg_read(UC_ARM64_REG_X0)
    if name=='_lck_mtx_lock':
        assert arg==start+8 and not locked
        locked=True
    elif name=='_lck_mtx_unlock':
        assert arg==start+8 and locked
        locked=False
    elif name=='_thread_call_enter':
        assert arg==start+16 and locked
    elif name=='_IOLockSleep':
        assert locked and arg==start+8 and complete
        assert uc.reg_read(UC_ARM64_REG_X0+1)==complete
        uc.mem_write(complete+8,struct.pack('<I',3))
    uc.reg_write(UC_ARM64_REG_X0,0)
    uc.reg_write(UC_ARM64_REG_PC,uc.reg_read(UC_ARM64_REG_LR))

for k in ('_lck_mtx_lock','_lck_mtx_unlock','_thread_call_enter','_IOLockSleep'):
    pc = syms[k]&mask
    cpu.hook_add(UC_HOOK_CODE,standin,k,begin=pc,end=pc)

def call(fn,*args):
    cpu.reg_write(UC_ARM64_REG_SP,stack)
    cpu.reg_write(UC_ARM64_REG_LR,exit_pc)
    # The optional eighth argument is the medium-loan flag. Never inherit
    # a nonzero caller-saved register from an earlier emulator invocation.
    for n,x in enumerate(args+(0,)*(8-len(args))):
        cpu.reg_write(UC_ARM64_REG_X0+n,x)
    cpu.emu_start(fn,exit_pc,count=5000)
    assert cpu.reg_read(UC_ARM64_REG_PC)==exit_pc and not locked
    assert cpu.reg_read(UC_ARM64_REG_SP)==stack
    return cpu.reg_read(UC_ARM64_REG_X0) & 0xffffffff

if root_stage:
    assert '_hesRootClient' in syms
    enc=addr('__ZN6hesufs8RootRead6encode')
    utrd,ucd=start+0x600,start+0x700
    for lba in (57510656,61049088,61761280):
        for n in (5,28,32,56,63,64,65,128,129,192,193,255,256):
            nr=(n+63)//64
            for maskbits in ((1<<nr)-1,sum(1<<(i*5) for i in range(nr))):
                cpu.mem_write(utrd,bytes(32))
                cpu.mem_write(ucd,bytes(160))
                assert call(enc,lba,n,maskbits,9,utrd,ucd)==1
                d=struct.unpack('<8I',cpu.mem_read(utrd,32))
                c=cpu.mem_read(ucd,160)
                assert d[0]==0x05000000 and d[7]==0x180000+nr
                assert c[:4]==bytes([1,64,0,9]) and c[16]==0x28 and not c[17]
                assert int.from_bytes(c[18:22],'big')==lba and int.from_bytes(c[23:25],'big')==n
                assert int.from_bytes(c[12:16],'big')==n*4096
                for j,slot in enumerate(i for i in range(16) if (maskbits>>i)&1):
                    assert struct.unpack_from('<QII',c,96+16*j)==(0x110800000+slot*262144,0,min(64,n-64*j)*4096-1)
            for client in (0x11001c000,0x11001c000+28*4096*(64-(n+27)//28)):
                cpu.mem_write(utrd,bytes(32))
                cpu.mem_write(ucd,bytes(160))
                assert call(enc,lba,n,1<<31,9,utrd,ucd,client)==1
                d=struct.unpack('<8I',cpu.mem_read(utrd,32))
                c=cpu.mem_read(ucd,160)
                assert d[0]==0x05000000 and d[7]==0x180000+nr and c[16]==0x28 and not c[17]
                assert int.from_bytes(c[18:22],'big')==lba and int.from_bytes(c[23:25],'big')==n
                for j in range(nr):
                    assert struct.unpack_from('<QII',c,96+16*j)==(client+j*262144,0,min(64,n-64*j)*4096-1)
    for client in (0,0x11001b000,0x11001d000,0x11001c000+55*28*4096,0x110800000,0xfffffffffffff000):
        cpu.mem_write(utrd,bytes(32))
        cpu.mem_write(ucd,bytes(160))
        assert not call(enc,57510656,256,1<<31,9,utrd,ucd,client)
        assert not any(cpu.mem_read(utrd,32)) and not any(cpu.mem_read(ucd,160))
    for off,n,m,tag in ((57510655,5,1,0),(61774592,1,1,0),(120162816,1,1,0),
                         (57510656,256,15,16),(57510656,257,31,0),(57510656+511,2,1,0),
                         (57510656,1,0x10000,0),(57510656,256,7,0),(57510656,64,1,64)):
        cpu.mem_write(utrd,bytes(32))
        cpu.mem_write(ucd,bytes(160))
        assert not call(enc,off,n,m,tag,utrd,ucd)
        assert not any(cpu.mem_read(utrd,32)) and not any(cpu.mem_read(ucd,160))
    print('Linked ARM64 UFS root: read-only READ(10), 1 MiB, 3 windows, PRD bounds and Data exclusions OK')
if has_data:
    # Exercise the final arm64e encoder on synthetic memory. No MMIO.
    encode=addr('__ZNK8hesstore11DataCommand6encode')
    packet,utrd,ucd=start+0x500,start+0x600,start+0x700
    def cdb(kind,lba,runs,phase=3,accept=True):
        cmd=struct.pack('<4I',kind,lba,sum(n for i,n in runs),len(runs))
        cmd+=b''.join(struct.pack('<II',i,n) for i,n in runs)
        cpu.mem_write(packet,cmd.ljust(48,b'\0'))
        cpu.mem_write(utrd,bytes(32))
        cpu.mem_write(ucd,bytes(160))
        assert call(encode,packet,phase,7,utrd,ucd)==int(accept)
        d=struct.unpack('<8I',cpu.mem_read(utrd,32))
        c=cpu.mem_read(ucd,160)
        if not accept:
            assert not any(d) and not any(c)
            return
        read=kind in (0,5)
        assert d[0]==(0x05000000 if read else 0x01000000 if kind==3 else 0x03000000)
        assert d[7]==0x180000+len(runs)
        assert c[:4]==bytes((1,0x40 if read else 0 if kind==3 else 0x20,0,7))
        assert c[16:18]==bytes((0x28 if read else 0x35 if kind==3 else 0x2a,8 if kind in (2,4) else 0))
        assert int.from_bytes(c[18:22],'big')==lba
        assert int.from_bytes(c[23:25],'big')==sum(n for i,n in runs)
        assert int.from_bytes(c[12:16],'big')==sum(n for i,n in runs)*4096
        for k,(i,n) in enumerate(runs):
            assert struct.unpack_from('<QII',c,96+k*16)==(0x110800000+i*262144,0,4096*n-1)
    for kind in (0,1,2):
        cdb(kind,120162816,[(5,64),(2,64),(7,64),(0,64)])
        for bad in (0,57510400,62753280,120162686,124357120):
            cdb(kind,bad,[(1,1)],accept=False)
        cdb(kind,124357119,[(7,2)],accept=False)
    cdb(3,0,[])
    cdb(4,120162687,[(16,1)],phase=2)
    for phase in (0,1,3,4):
        cdb(4,120162687,[(16,1)],phase,False)
    cdb(1,120162687,[(16,1)],accept=False)
    cdb(2,120162816,[(0,64)],phase=1,accept=False)
    print('Linked ARM64 UFS: HES GPT bounds, 1 MiB PRDT, FUA, SYNCHRONIZE CACHE and header gate OK')

first=57510656
total = b'MARK UFS TAIL n=' in image.data
paired=56 if total else 28
lo, hi=extra+0x8000, extra+0x8000+63*28*4096
for offset in (457,480,510):
    assert call(queue,first+offset,paired,0,0,lo,0,hi)==64
assert call(queue,61049088-28,paired,0,0,lo,0,hi)==64
assert call(queue,first,paired,0,0,lo,0,hi)==63
assert calls.count('_thread_call_enter')==1
assert struct.unpack('<I',cpu.mem_read(size,4))==(1,)
assert struct.unpack('<I',cpu.mem_read(fifo,4))==(63,)
job=jobs+63*job_size
assert struct.unpack('<5I4x3Q',cpu.mem_read(job,root_fields))==(first,28,1,64,28,lo,0,hi)
assert call(direct,mcq,job,base)==1
complete=job
assert call(wait,63,1)==1 and calls.count('_IOLockSleep')==1
assert call(wait,63,0)==0
call(release,63)
assert not any(cpu.mem_read(job+8,4))

# Test every possible page offset in all three root extents. Only full
# 56-page ranges within one verification group are valid as a direct pair.
for origin in (57510656,61049088,61761280):
    for offset in range(512):
        cpu.mem_write(job,struct.pack('<I',origin+offset))
        assert call(direct,mcq,job,base)==int(offset<=456)
cpu.mem_write(job,struct.pack('<I',first))
for a,b,ok in ((hi,lo,1),(lo,lo,0),(lo,lo+27*4096,0),(hi,hi-27*4096,0),
               (lo,hi+1,0),(extra,hi,0),(lo,extra,0),(lo,base-4096,0),
               (lo,(1<<36)-28*4096,1),(lo,(1<<36)-27*4096,0)):
    cpu.mem_write(job+24,struct.pack('<QQQ',a,0,b))
    assert call(direct,mcq,job,base)==ok
print('Linked ARM64 UFS: single tag, dual PRDs, one wait, release, 1536 offsets and DMA exclusions OK')
if total:
    for n in range(29,57):
        # Exercise both PRDs near the top of the address range and the last
        # page of a group. The shorter range may end exactly at either limit.
        last=first+512-n
        top=(1<<36)-(n-28)*4096
        cpu.mem_write(job,struct.pack('<6I3Q',last,28,1,64,n-28,n,lo,0,top))
        assert call(direct,mcq,job,base)==1
        for offset,fmt,w in [(0,'I',last+1),(16,'I',n-29),(20,'I',n+1),(40,'Q',top+4096),
                             (40,'Q',lo+27*4096),(40,'Q',lo-(n-29)*4096)]:
            saved=cpu.mem_read(job+offset,struct.calcsize('<'+fmt))
            cpu.mem_write(job+offset,struct.pack('<'+fmt,w))
            assert call(direct,mcq,job,base)==0
            cpu.mem_write(job+offset,bytes(saved))
    cpu.mem_write(job,bytes(48))
    print('Linked ARM64 UFS: short final PRDs, admitted lengths and exact DMA boundaries OK')

if b'MARK STAGEUI tries=' in image.data:
    # Execute the linked LP64 policy through enqueue, using test uptime (ms)
    # and the same lastInput field used by the launch governor.
    timer=10000
    def service(uc,pc,size,name):
        x=UC_ARM64_REG_X0
        if name=='_absolutetime_to_nanoseconds':
            uc.mem_write(uc.reg_read(x+1),struct.pack('<Q',uc.reg_read(x)*1000000))
        uc.reg_write(x,timer if name=='_mach_absolute_time' else 0)
        uc.reg_write(UC_ARM64_REG_PC,uc.reg_read(UC_ARM64_REG_LR))
    services=[]
    for k in ('_mach_absolute_time','_absolutetime_to_nanoseconds','_snprintf','_hes_record'):
        pc=syms[k]&mask
        services.append(cpu.hook_add(UC_HOOK_CODE,service,k,begin=pc,end=pc))
    def write(address,data):
        if not any(lo<=address<=hi for lo,hi,_ in cpu.mem_regions()):
            load_page(cpu,None,address,None,None,None)
        cpu.mem_write(address,data)
    medium=addr('_hesWideMedium')
    dock=addr('_hes_dock_snapshot')
    worker_base=addr('__ZL7hesPerf')
    counts=addr('__ZZ13hesWideMediumE6totals')
    # The previous synthetic direct command is no longer queued.
    write(head,bytes(8))
    write(dock,bytes(4))
    assert call(medium,first,15)==64
    write(dock,struct.pack('<I',511))
    # With Dock active and no recorded input, medium() must read only the
    # 64-bit input timestamp from HesPerfWorker. Verify the actual access
    # before injecting synthetic time. R175s adds panelWake ahead of it.
    reads=[]
    hook=cpu.hook_add(UC_HOOK_MEM_READ,
        lambda uc,access,address,size,value,unused: reads.append((address,size)),
        begin=worker_base,end=worker_base+0xbff)
    assert call(medium,first,16)==64
    cpu.hook_del(hook)
    (last_input,width),=reads
    # Balanced retry adds a 32-bit request plus alignment before CanoePerf.
    offset=0x9c0+8*int('_hes_gpu_panel_wake' in syms)+8*int('_hes_retire_votes' in syms)
    if b'MARK GMU DDR ms=' in image.data:
        # TSENS mapping and its attempted flag (24 bytes), temperature
        # state (16), two-latch state (24) and two ACK counters (8).
        offset+=24+16+24+8
        if b'MARK GMU DDR ms=%u 422=%u 646=%u ui=%u\0' in image.data:
            # uiTakes follows ddrJobs[2]. The subsequent MotionGpu
            # requires 8-byte alignment. tapDown and tapUp are later
            # than lastInput and do not contribute to this offset.
            assert b'MARK GMU motion ms=' in image.data
            offset+=4+4
    if b'MARK GMU motion ms=' in image.data:
        # XO0 load (five 64-bit values, two flags and alignment), the
        # hold deadline and four 32-bit counters precede lastInput.
        assert '_hes_gpu_busy_ticks' in syms and b'MARK GMU DDR ms=' in image.data
        offset+=48+8+4*4
        if '_hes_ws_cost_stamp' in syms:
            # Extra 32-bit costSamples, then alignment for the timer.
            assert b' t%x/%x c%x' in image.data
            offset+=8
        if b'MARK GMU STEP ms=' in image.data:
            # Two 32-bit counters. With UI memory latency enabled the
            # intermediate frequency also owns a 64-byte MotionGpu.
            assert '_hes_ws_cost_stamp' in syms
            offset+=8
            if b'MARK MEMLAT UI ' in image.data:offset+=64
            if b'MARK GMU STEP ms=%u active=%u ack826=%u open=%u\0' in image.data:
                # TapBurst precedes lastInput only for the UI MEMLAT profile.
                # GpuLoad (48), release (8), samples (4), alignment (4).
                assert b'MARK MEMLAT UI ' in image.data
                offset+=48+8+4+4
        if b'MARK MEMLAT UI ' in image.data:
            # MotionGpu::continuous follows the 64-bit hold deadline.
            # One flag and seven bytes of alignment precede the counters.
            assert b'MARK MEMLAT rc=' in image.data and '_hes_ws_cost_stamp' in syms
            offset+=8
            if b' g%x/%x\0' in image.data:
                # FrameBandwidth now has two input clocks (16), a
                # separate Compositor pair (24), and scrollPair fills
                # a new 8-byte slot after these aligned fields.
                offset+=2*8+24+8
    if b'MARK OPP idle ms=' in image.data:
        # steadyPanel, restMask, lowReports and aligned storageCheck add
        # 24 bytes. Each domain stores its initial code and two idle flags.
        offset+=24+2*8
    assert width==8 and last_input-worker_base==offset,(width,hex(last_input-worker_base))
    for t in (0,timer+1,timer-6000):
        write(last_input,struct.pack('<Q',t))
        assert call(medium,first,16)==64
    write(last_input,struct.pack('<Q',timer-5999))
    assert call(medium,first,29)==64
    assert call(medium,first+498,15)==64
    assert call(medium,first,28)==0
    assert call(medium,first+28,15)==64
    assert struct.unpack('<II',cpu.mem_read(jobs,8))==(first,28)
    assert struct.unpack('<I',cpu.mem_read(size,4))==(1,)
    assert struct.unpack('<6I',cpu.mem_read(counts,24))==(0,0,0,3,1,28)
    print('Linked ARM64 UFS: Dock, 5999/6000 ms, group limit, FIFO guard and split counters OK')
    if b'MARK STAGEPAIR tries=' in image.data:
        stream=addr('_hesWideStreamPair')
        other=start+0x6800
        def second():
            return struct.unpack('<I',cpu.mem_read(other,4))[0]
        def reset_stream():
            write(head,bytes(8))
            for j in range(16):
                write(jobs+j*job_size,struct.pack('<5I4x3Q',0,0,0,64,0,0,0,0))
        assert call(stream,first,28,other)==64 and second()==64  # queue busy
        reset_stream()
        write(dock,bytes(4))
        assert call(stream,first,28,other)==64 and second()==64
        write(dock,struct.pack('<I',511))
        write(last_input,bytes(8))
        assert call(stream,first,28,0)==64
        assert call(stream,first,27,other)==64 and second()==64
        assert call(stream,first+457,28,other)==64 and second()==64
        for j in (0,1,2,3,6,13):
            reset_stream()
            write(jobs+j*job_size,struct.pack('<5I4x3Q',first,5,2,64,0,0,0,0))
            assert call(stream,first+56,28,other)==64 and second()==64
            assert not any(cpu.mem_read(head,8))
        for origin in (57510656,61049088,61761280):
            for offset in (0,228,456):
                reset_stream()
                assert call(stream,origin+offset,28,other)==0 and second()==1
                assert struct.unpack('<2I',cpu.mem_read(head,8))==(0,2)
                assert struct.unpack('<2I',cpu.mem_read(fifo,8))==(0,1)
                for j in (0,1):
                    assert struct.unpack('<5I4x3Q',cpu.mem_read(jobs+j*job_size,root_fields))==(
                        origin+offset+j*28,28,1,64,0,0,0,0)
                assert not any(cpu.mem_read(jobs+2*job_size+8,4))
                assert not any(cpu.mem_read(jobs+3*job_size+8,4))
        reset_stream()
        print('Linked ARM64 UFS: stream dual staging, four free extents, partial and queued rejection OK')
    if b'MARK DVFS ms=' in image.data:
        assert b'MARK OPP top=' in image.data
        # Exercise the actual filtered observation in the fileset, replacing
        # only XNU's current-thread lookup, classifier and clock services.
        observer=addr('_hesObserveReadClass')
        observed=[]
        touched=[]
        def read_class(uc,pc,size,k):
            reg=UC_ARM64_REG_X0
            if k=='_current_thread':
                uc.reg_write(reg,thread)
            else:
                assert thread and uc.reg_read(reg)==thread
                observed.append(cls)
                uc.reg_write(reg,cls)
            uc.reg_write(UC_ARM64_REG_PC,uc.reg_read(UC_ARM64_REG_LR))
        for k in ('_current_thread','_thread_get_perfcontrol_class'):
            pc=syms[k]&mask
            services.append(cpu.hook_add(UC_HOOK_CODE,read_class,k,begin=pc,end=pc))
        def observation_write(uc,access,address,length,value,arg):
            if start<=address<stack:
                return
            assert last_input<address<last_input+256 and length==8 and value==timer
            touched.append(address)
        services.append(cpu.hook_add(UC_HOOK_MEM_WRITE,observation_write))
        thread=start+0x900
        cls=7
        for value in (0,timer+1,timer-4000):
            write(last_input,struct.pack('<Q',value))
            call(observer)
            assert not touched and not observed
        write(last_input,struct.pack('<Q',timer-3999))
        thread=0
        call(observer)
        assert not touched and not observed
        thread=start+0x900
        for cls in (0,1,2,3,4,5,6,8,10,0xffffffff,7,9):
            write(last_input,struct.pack('<Q',timer-3999))
            before=len(touched)
            call(observer)
            assert observed[-1]==cls and len(touched)-before==int(cls in (7,9))
            timer+=1
        assert len(touched)==2 and len(set(touched))==1
        assert struct.unpack('<Q',cpu.mem_read(touched[-1],8))==(timer-1,)
        print('Linked ARM64 CPU: UI/User Initiated submitters only, missing thread and 3999/4000 ms OK')
    for hook in services:
        cpu.hook_del(hook)

if b'HESReadMeter\0' in image.data:
    assert b'MARK STAGEUI tries=' in image.data
    meter=addr('_hesReadMeter')
    hz=19200000
    tick=100*hz
    samples=[]
    published=[]
    traced=[]
    numbered=b'MARK METER2 q=' in image.data
    detailed=b'MARK ROOT IO ' in image.data
    io_armed=[]
    io_sent=[]
    if detailed:
        assert root_stage and numbered
        assert b'MARK ROOT SNOOP ' in image.data and '_hesRootRecover' in syms and '_hesRootProof' in syms
    output=start+0x4000
    # Only substitute external clock reads and text output. The global
    # counters, error checks and atomic trace limiter are the linked code.
    def meter_service(uc,pc,size,what):
        x=UC_ARM64_REG_X0
        if isinstance(what,tuple):
            reg,clock=what
            uc.reg_write(x+reg,hz if clock=='hz' else tick)
            uc.reg_write(UC_ARM64_REG_PC,pc+4)
            return
        if what=='_snprintf':
            assert uc.reg_read(x+1)==96
            fmt=image.read(uc.reg_read(x+2)|high,80).split(b'\0')[0]
            args=struct.unpack('<5Q',uc.mem_read(uc.reg_read(UC_ARM64_REG_SP),40))
            if uc.reg_read(x)==output:
                assert fmt==b'MARK UFSMETER t=%llu hz=%u p=%u d=%u err=%u'
                samples.append(tuple(v if not i else v&0xffffffff for i,v in enumerate(args)))
            elif detailed and fmt.startswith(b'MARK ROOT IO '):
                assert fmt==b'MARK ROOT IO %x %x %x %x %x %x %x %x %x'
                args=struct.unpack('<9Q',uc.mem_read(uc.reg_read(UC_ARM64_REG_SP),72))
                assert (args[0]&0xffffffff)==len(samples) and len(io_armed)==len(io_sent)
                io_armed.append((uc.reg_read(x),len(samples)))
            else:
                assert numbered and fmt==b'MARK METER2 q=%u t=%llu h=%u p=%u d=%u'
                assert tuple(v if i==1 else v&0xffffffff for i,v in enumerate(args))==(
                    len(samples),tick,hz,18249,0xf0000000)
                traced.append((uc.reg_read(x),len(samples)))
        elif detailed and len(io_armed)>len(io_sent):
            assert io_armed[-1]==(uc.reg_read(x),len(samples))
            assert len(published)==len(io_sent)+1
            io_sent.append(len(samples))
        else:
            if numbered:
                assert traced[-1]==(uc.reg_read(x),len(samples)) and len(traced)==len(published)+1
            else:
                assert uc.reg_read(x)==output
            published.append(samples[-1])
        uc.reg_write(UC_ARM64_REG_PC,uc.reg_read(UC_ARM64_REG_LR))
    seen=set()
    end=min(v&mask for v in syms.values() if v>(meter|high))
    for pc in range(meter,end,4):
        op,=struct.unpack('<I',image.read(pc|high,4))
        clock={0xd53be000:'hz',0xd53be040:'tick'}.get(op&~31)
        if clock:
            seen.add(clock)
            cpu.hook_add(UC_HOOK_CODE,meter_service,(op&31,clock),begin=pc,end=pc)
    assert seen=={'hz','tick'}
    for k in ('_snprintf','_hes_record'):
        pc=syms[k]&mask
        cpu.hook_add(UC_HOOK_CODE,meter_service,k,begin=pc,end=pc)
    pages=addr('__ZL12storageReads')
    fault=addr('__ZL11storageFail')
    integrity=addr('__ZL16integrityFailure')
    demand=addr('_hesDemandPages')
    def put(pos,value):
        write(pos,struct.pack('<I',value))
    put(dock,0)
    put(pages,18249)
    put(demand,0xf0000000)
    put(fault,0)
    put(integrity,0)
    def check(error,n):
        prev=len(samples)
        call(meter,output)
        assert len(samples)==prev+1 and len(published)==n
        if detailed:
            assert len(io_sent)==n and io_sent==[q for _,q in traced]
        assert samples[-1]==(tick,hz,18249,0xf0000000,error),samples[-1]
    check(0,0)
    put(dock,511)
    check(0,1)
    if numbered:
        base_tick=tick
        for n in range(2,17):
            tick+=hz//100
            check(0,n)
        for _ in range(20):
            tick+=1
            check(0,16)
        tick=base_tick+hz//4-1
        check(0,16)
        tick+=1
        check(0,17)
    else:
        tick+=hz//4-1
        check(0,1)
        tick+=1
        check(0,2)
    count=len(published)
    tick+=hz
    for flag in (fault,integrity):
        put(flag,1)
        check(1,count)
        put(flag,0)
    hz=0
    check(1,count)
    hz=19200000
    check(0,count+1)
    if numbered:
        tick+=hz*5
        for n in range(1,14):
            tick+=hz//100
            check(0,count+1+n)
        assert [q for _,q in traced[-13:]]==list(range(len(samples)-12,len(samples)+1))
        print('Linked ARM64 UFS meter: 13 numbered snapshots, 16-query burst, 250 ms refill and faults OK')
    else:
        print('Linked ARM64 UFS meter: device ticks, 4 KiB counts, Dock, 250 ms limiter and fault paths OK')
