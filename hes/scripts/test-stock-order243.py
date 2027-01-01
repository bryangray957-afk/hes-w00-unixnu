"""Trace HES EFI connect -> initial SETUP -> RunStop with synthetic services."""
import hashlib
import struct
from pathlib import Path
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE
from unicorn import arm64_const as arm

root = Path('private/boot-input')
blob = (root/'modules/94f8a6a7-dc34-4101-88c1-99179cceae83.efi').read_bytes()
assert hashlib.sha256(blob).hexdigest() == '9cbd205a22a7f939db1c11afb5bdcab3299b03e237f95ca821d392338b3e081a'
assert blob in (root/'volume1.fv').read_bytes()

def replay(run, phy, empty=False, timeout=False, payload=0x400000, completion=None, follow=False, busy_count=2, final_status=0):
    u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    u.mem_map(0,len(blob))
    u.mem_write(0,blob)
    ctx,req,sg,desc,table,service=range(0x100000,0x106000,4096)
    core,base,trb=ctx+0x200,0x200000,0x300000
    u.mem_map(ctx,0x10000)
    u.mem_map(trb,4096)
    first_trb=trb+32
    def ptr(a,b):
        u.mem_write(a,struct.pack('<Q',b))
    ptr(ctx+0x1f0,base)
    ptr(ctx+0xa8,service)
    u.mem_write(service+0x90,b'\x01')
    ptr(0x164e8,service)
    ptr(service+0x48,0x10e000)
    ptr(req+0x450,sg)
    ptr(ctx+0xde0,payload)
    ptr(core+0x20,desc)
    u.mem_write(desc+8,struct.pack('<QQI',0x100401000,trb,4096))
    u.mem_write(core,struct.pack('<I4xBB6xQ',base,1,0,table))
    ptr(desc+0x20,first_trb)
    ptr(desc+0x28,first_trb)
    X=arm.UC_ARM64_REG_X0
    u.reg_write(X,ctx)
    u.reg_write(X+1,1)
    u.reg_write(arm.UC_ARM64_REG_SP,0x10f000)
    u.reg_write(arm.UC_ARM64_REG_LR,0x10d000)
    regs={0xc704:run<<31,0xc200:phy}
    events=[]
    samples=[]
    ordering=[]
    if completion is not None:
        assert run and empty and not timeout
        ptr(0x16500,service)
        ptr(service+0xf8,0x10b000)
    def endpoint():
        return struct.unpack('<IB',u.mem_read(core+0x18,5))

    # Model reset completion by clearing CSRST only. RunStop is an input,
    # not a measured reset value. Service returns do not simulate elapsed time.
    def step(cpu,pc,size,data):
        if completion is not None:
            if pc==0x10b000:
                assert cpu.reg_read(X)==10
                samples.append('stall')
                cpu.reg_write(arm.UC_ARM64_REG_PC,cpu.reg_read(arm.UC_ARM64_REG_LR))
                return
            if pc==0xa594 and 'handled' not in samples:
                samples.append('handled')
                cpu.emu_stop()
                return
            if pc==0xbf50 and cpu.reg_read(arm.UC_ARM64_REG_LR)==0xa4cc:
                samples.append('error')
                cpu.reg_write(arm.UC_ARM64_REG_PC,0xa4cc)
                return
        if pc==0xbe3c and 'ep0' in events:
            assert blob[pc:pc+4]==bytes.fromhex('bf3f03d5')
            ordering.append(cpu.reg_read(arm.UC_ARM64_REG_LR)-4)
        if pc in (0x6e3c,0x9b58):
            events.append(hex(pc))
        if pc==0x9b58:
            assert cpu.reg_read(X+1)==req+16
            assert cpu.mem_read(req+16,3)==bytes([0,0,2])
            assert cpu.mem_read(req+24,4)==struct.pack('<I',8)
            assert cpu.mem_read(first_trb,16)==struct.pack('<QII',payload,8,0x823)
            assert cpu.mem_read(req+0x38,8)==struct.pack('<Q',first_trb)
        if pc not in (0xea18,0x87e4,0xbe64,0xbed8,0xa7ec,0x5e7c,0x10e000,
                      0xc140,0xc1e4,0xe81c,0x8bf4,0xc958,0x53ec,0xc878,0x210c,0xbf50):
            return
        a,b,c,d,e,f,g,h=[cpu.reg_read(X+i) for i in range(8)]
        lr=cpu.reg_read(arm.UC_ARM64_REG_LR)
        ret=0
        if pc==0xbe64:
            assert 0xc000<=a-base<0xd000
            if completion is not None and a-base==0xc80c and 500000 in events:
                assert lr==0xa82c
                samples.append('poll')
                if samples.count('poll')==busy_count+1:
                    regs[0xc80c]=0x350106|(final_status<<12)
            ret=regs.get(a-base,0)
        elif pc==0xbed8:
            off=a-base
            assert 0xc000<=off<0xd000
            if 'ep0' in events and off in (0xc800,0xc804,0xc808,0xc80c):
                ordering.append(off)
            regs[off]=b
            if completion is not None and off==0xc40c and 500000 in events:
                assert b==4
                samples.append('ack')
            if off==0xc720 and b==3: events.append('ep0')
            if off==0xc80c and b&15==6:
                assert ordering==[0x99ec,0xc800,0xc804,0xc808,0x9154,0xc80c],ordering
                assert regs[0xc704]>>31==run
                assert (regs[0xc808],regs[0xc804])==(1,0x401020)
                events.append(hex(b))
            if off==0xc704 and lr!=0x10d000:
                assert b>>31==run
            if off==0xc704 and lr==0x10d000:
                assert b>>31==1
                events.append('run')
        elif pc==0xa7ec:
            if lr in (0x9df8,0x6f30):
                assert (a-base,b,c)==(0xc80c,0x400,0)
                events.append(d)
                if completion is not None:
                    assert d==500000
                    samples.append(endpoint())
                    return
            if timeout and lr==0x6f30:
                ret=0x80000009
            else:
                regs[a-base]&=~b
        elif pc==0x10e000:
            cpu.mem_write(e,b'\0')
        elif pc==0xc140:
            assert b==16
            cpu.mem_write(a,bytes(b))
        elif pc==0xc1e4:
            assert c==16
            cpu.mem_write(a,bytes(cpu.mem_read(b,c)))
        elif pc==0xe81c:
            ret=0x100401000 if a==4096 else 0x108000
        elif pc==0x8bf4:
            assert a==core
            cpu.mem_write(core+0x18+c*32,struct.pack('<I',1))
        elif pc==0xc958:
            assert a==ctx+0x7c8
            ret=int(empty)
        elif pc==0x53ec:
            ptr(b,req)
        elif pc==0xc878:
            assert (a,b)==(ctx+0x7c8,req)
            events.append('queued')
        elif pc==0xbf50:
            if not empty:
                assert lr==0x6aac
                events.append('already-queued')
            else:
                assert timeout and lr==0x6f4c,(hex(lr),events)
                events.append('timeout-log')
        cpu.reg_write(X,ret)
        cpu.reg_write(arm.UC_ARM64_REG_PC,lr)
    u.hook_add(UC_HOOK_CODE,step)
    u.emu_start(0x6124,0x10d000,count=20000)
    assert u.reg_read(arm.UC_ARM64_REG_PC)==0x10d000
    expected=['ep0','0x6e3c']
    if empty:
        expected+=['0x9b58','0x506' if run else '0x406']
        if not run:
            expected.append(10000)
        expected.append(500000)
        if timeout:
            expected.append('timeout-log')
        expected.append('queued')
    else:
        expected.append('already-queued')
    assert events==expected+['run'],events
    if completion is not None:
        # Give DEPCMD and the event different IDs to distinguish their sources.
        assert samples==[(4,0)]+['poll','stall']*busy_count+['poll'],samples
        assert endpoint()==(4,0) and regs[0xc80c]==(0x350106|(final_status<<12))
        ring=0x109000
        u.mem_write(core+5,b'\x01')
        u.mem_write(table,struct.pack('<QQI',ring,ring,4096))
        def inject(event):
            u.mem_write(table,struct.pack('<QQI',ring,ring,4096))
            u.mem_write(ring,struct.pack('<I',event))
            regs[0xc40c]=4
            u.reg_write(arm.UC_ARM64_REG_X19,ctx)
            u.reg_write(arm.UC_ARM64_REG_SP,0x10f000)
            samples.clear()
            u.emu_start(0x6348,0x10d000,count=500)
            assert samples in (['ack','handled'],['ack','error','handled']),samples
        inject(completion)
        assert ('error' in samples)==(completion==0x062a11c0)
        if follow:
            pc=arm.UC_ARM64_REG_PC
            saved=endpoint()
            # Duplicate completion with another ID should not replace a
            # completed or failed state. Pending cases skip this injection.
            if saved[0]!=4:
                inject(0x065501c0)
                assert endpoint()==saved
            # Type 1 must pass the state gate before accessing the TRB.
            inject(0x40)
            assert endpoint()==saved
            u.emu_start(0xa594,0xa5d4,count=16)
            gate=u.reg_read(pc)
            assert gate in (0xa314,0xa5d4),hex(gate)
            # Probe the independent EndTransfer selector up to its call.
            u.reg_write(X,core)
            u.reg_write(X+1,0)
            u.reg_write(X+2,0)
            u.reg_write(arm.UC_ARM64_REG_SP,0x10f000)
            u.emu_start(0x9ee8,0x9f88,count=29)
            if u.reg_read(pc)==0x9f5c:
                u.emu_start(0x9f5c,0x9f88,count=11)
            stop=u.reg_read(pc)
            if saved[1]==0xff:
                assert stop==0x9fc4,hex(stop)
            else:
                assert stop==0x9f88,hex(stop)
                assert u.mem_read(u.reg_read(X+3)+12,4)==struct.pack('<I',(saved[1]<<16)|0xd08)
            return saved,gate==0xa5d4
        return endpoint()
    return events

for run in (0,1):
    for phy in (0,64):
        for empty,timeout in [(False,False),(True,False),(True,True)]:
            print(f'run={run} phy={phy} empty={empty} timeout={timeout}',replay(run,phy,empty,timeout))
print('HES EFI 12 connect and EP0 ordering cases including native SETUP TRB 0823 passed')

for run in (0,1):
    for phy in (0,64):
        replay(run,phy,empty=True,payload=0x100400000)
print('HES EFI 4 additional SETUP TRBs retained the high payload address word')

for event,expected in [(0x062a01c0,(2,42)),(0x06aa01c0,(2,42)),
                       (0x062a11c0,(1,255)),(0x072a01c0,(4,0)),
                       (0x062a0180,(4,0)),(0x062a01c2,(4,0))]:
    for phy in (0,64):
        result=replay(1,phy,empty=True,completion=event)
        assert result==expected,(hex(event),result)
    print(f'EP0 after DEPCMD resource 35 and event {event:08x}: state={result[0]} resource={result[1]:02x}')

for event,state,resource,accept in [(0x060001c0,2,0,True),(0x067f01c0,2,127,True),
                                    (0x062a11c0,1,255,False),(0x072a01c0,4,0,False),(0x40,4,0,False)]:
    row=replay(1,0,empty=True,completion=event,follow=True)
    assert row==((state,resource),accept),row
    print(f'EFI {event:08x} state={state} resource={resource:02x} type1 TRB gate={accept}')

# Running EFI checks CMDACT here. Inject a distinct subsequent event status.
for status in range(16):
    for count in (0,1,3):
        assert replay(1,0,empty=True,completion=0x062a01c0,busy_count=count,final_status=status)==(2,42)
        assert replay(1,0,empty=True,completion=0x062a11c0,busy_count=count,final_status=status)==(1,255)
print('EFI running 96 samples: one idle read ends polling, event status decides resource state')
