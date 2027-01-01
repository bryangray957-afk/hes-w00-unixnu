# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Exercise the unmodified 26C5035r Bluetooth UART selector in memory.

Supply the stock guest daemon or its arm64e slice. No service, process
environment, system settings, serial device or pairing store is touched.
"""
import hashlib
from pathlib import Path
import struct
import sys
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm64_const import (UC_ARM64_REG_X0 as X, UC_ARM64_REG_PC as PC,
                                 UC_ARM64_REG_SP as SP, UC_ARM64_REG_LR as LR)

def load(source):
    data=Path(source).read_bytes()
    if data[:4]==bytes.fromhex('cafebabe'):
        assert hashlib.sha256(data).hexdigest()=='eb0d4a8566365f95df5b6bc42537cef2cc1cec785834e507a55df9930c0dd539'
        count=struct.unpack_from('>I',data,4)[0]
        base_and_size=[(at,n) for cpu,sub,at,n,align in
                       struct.iter_unpack('>5I',data[8:8+20*count])
                       if cpu==0x100000c and sub==0x80000002]
        (base,size),=base_and_size
        assert base+size<=len(data)
        data=data[base:base+size]
    assert hashlib.sha256(data).hexdigest()=='82e244d5dcafbc150e820416ac7037debc9def106eae043ee51ed4e2c84e7721'
    # Only actual zero-filled common storage is an appropriate initial value.
    off=32
    for i in range(struct.unpack_from('<I',data,16)[0]):
        cmd,n=struct.unpack_from('<II',data,off)
        if cmd==25:
            for k in range(struct.unpack_from('<I',data,off+64)[0]):
                at=off+72+80*k
                addr,size,fileoff=struct.unpack_from('<QQI',data,at+32)
                if addr<=0x100be1914<addr+size:
                    assert fileoff==0 and data[at:at+9]==b'__common\0'
                    return data
        off+=n
    raise AssertionError('missing chipset storage')

def selector(data,option,*,check_hci=False):
    u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    ram=0x2000000
    u.mem_map(0x180000,0x90000)
    u.mem_map(0x280000,0x10000)
    u.mem_map(0x8c0000,0x340000)
    u.mem_map(ram,0x8000)
    u.mem_write(0x1ffc68,data[0x1ffc68:0x2004ec])
    u.mem_write(0x183778,data[0x183778:0x1837a8])
    u.mem_write(0x193be0,data[0x193be0:0x193cb8])
    u.mem_write(0x1955ec,data[0x1955ec:0x19563c])
    u.mem_write(0x8d0000,data[0x8d0000:0xb00000])
    def word(a):
        return struct.unpack('<Q',u.mem_read(a,8))[0]
    def put(a,v):
        u.mem_write(a,struct.pack('<Q',v))
    # Map the two read-only name lists and only their ID/string fields.
    # The callbacks are never invoked. Resolve image-relative data pointers.
    def relative(a):
        return struct.unpack_from('<Q',data,a)[0]&0xffffff
    for start,n in ((0xb3a468,12),(0xb3a4d0,9)):
        for at in range(start,start+8*n,8):
            record=relative(at)
            assert 0xba4000<=record<0xba9000
            put(at,record)
            put(record,struct.unpack_from('<I',data,record)[0])
            put(record+8,relative(record+8))
        assert not relative(start+n*8)
    def arg(i=0):
        return u.reg_read(X+i)
    def string(a):
        return bytes(u.mem_read(a,128)).split(b'\0')[0]
    def stub(address,fn):
        def step(m,pc,size,ctx):
            v=fn()
            if v is not None:m.reg_write(X,v)
            m.reg_write(PC,m.reg_read(LR))
        u.hook_add(UC_HOOK_CODE,step,begin=address,end=address)
    cursor=0
    def env():
        assert string(arg())==b'BT_HCI_TRANSPORT'
        u.mem_write(ram+32,option+b'\0')
        return ram+32
    def copy():
        v=string(arg(1))
        assert arg(2)==arg(3)==256 and len(v)<256
        u.mem_write(arg(),v+b'\0')
        return len(v)
    def token():
        nonlocal cursor
        assert string(arg(1))==b':'
        cursor=arg() or cursor
        if not cursor:return 0
        start=cursor
        v=string(start)
        end=v.find(b':')
        if end>=0:
            u.mem_write(start+end,b'\0')
            cursor=start+end+1
        else:cursor=0
        return start if v else 0
    def duplicate():
        u.mem_write(ram+512,string(arg())+b'\0')
        return ram+512
    stub(0x8ce4d4,env)
    stub(0x8cdae4,copy)
    stub(0x8cf824,token)
    stub(0x8cf724,lambda:int(string(arg())!=string(arg(1))))
    stub(0x8cf744,duplicate)
    stub(0x285c2c,lambda:0) # log
    # Call just the driver lookup body when the selector supplies a name.
    def lookup(cpu,pc,size,ctx):
        cpu.reg_write(PC,0x200470)
    u.hook_add(UC_HOOK_CODE,lookup,begin=0x20046c,end=0x20046c)
    # Stop at the lookup's result, without running any caller epilogue.
    def result(cpu,pc,size,ctx):
        cpu.reg_write(PC,cpu.reg_read(LR))
    u.hook_add(UC_HOOK_CODE,result,begin=0x2004ec,end=0x2004ec)
    u.reg_write(SP,ram+0x7000)
    u.reg_write(X+19,ram)
    u.reg_write(X+20,ram+8)
    def run(start,end):
        u.emu_start(start,end,count=2000)
        assert u.reg_read(PC)==end
    if option is None:
        # Observed no-dongle, initial chipset 0, UART enum 3. Run the
        # actual default setter and UART table selection in the guest.
        run(0x2001d8,0x200200)
        run(0x200280,0x200400)
        assert word(0xbe1914)==1
    else:
        run(0x1ffc68,0x200400)
        assert not word(0xbe1914)
    if arg():
        assert not word(ram) and not word(ram+8)
        return None
    driver,transport=word(ram),word(ram+8)
    if check_hci:
        assert (driver,transport)==(0xba5488,0xba5650)
        # This guest calls transport->prestop (offset 96) for UART. The
        # H4BC slot exists while plain H4's is null on this release.
        assert relative(transport+96)==0xd8e14 and relative(0xba5598+96)==0
        assert string(0x9873bb)==b'/dev/cu.BLTH'
        # Run the real reset decision and the beginning of the vendor
        # version step. Stop before dispatch, without fabricating events.
        run(0x1955ec,0x19563c)
        run(0x193be0,0x193ca0 if option is None else 0x193c78)
    path=word(driver+16)
    return (string(word(transport+8)),string(word(driver+8)),string(path) if path else None)

def scan_arguments(data):
    """Replay the native command builders, without entering their submit routine.

    Exercise the third-party, non-vendor branch. Caller state and address
    records are fixture values. This checks arguments on each path, not
    their relative order on a live tablet.
    """
    from unicorn.arm64_const import UC_ARM64_REG_FP as FP
    u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    u.mem_map(0x240000,0x20000)
    u.mem_write(0x240000,data[0x240000:0x260000])
    page=0xbc3000
    u.mem_map(page,0x1000)
    stack=0x2000000
    u.mem_map(stack,0x4000)
    sp=stack+0x1000
    fp=stack+0x1400
    u.reg_write(SP,sp)
    u.reg_write(FP,fp)
    def run(start,end):
        u.emu_start(start,end,count=120)
        assert u.reg_read(PC)==end
    def submit(pc,index,count):
        # No callback is ever invoked. Stop at the real call site and
        # resolve the descriptor used by the guest's command encoder.
        call=struct.unpack_from('<I',data,pc)[0]
        assert call>>26==0x25 and (pc+4*(call&0x3ffffff))&0xfffffff==0x196a24
        assert u.reg_read(X)==index
        op=struct.unpack_from('<H',data,0xba61c8+index*24+2)[0]
        return op,struct.unpack('<'+'Q'*count,u.mem_read(sp,8*count))
    for own in range(4):
        # Select a different address slot each time. Native code reads
        # the type at byte 0 and passes a pointer past it for 0x2005.
        loc=page+0x141+7*own
        record=bytes([own,1,2,3,4,5,6])
        u.mem_write(page+0x140,bytes([own]))
        u.mem_write(loc,record)
        u.mem_write(page+0xe10,b'\1')
        u.mem_write(page+0xe1d,b'\0')
        u.mem_write(page+0xddf,b'\0')
        u.reg_write(X+19,40)
        u.reg_write(X+20,30)
        u.reg_write(X+24,page)
        run(0x25912c,0x2592b8)
        # The pointer authentication instruction only signs the callback.
        # Inspect the arguments before the callback is materialized.
        run(0x2592c8,0x2592cc)
        assert submit(0x2592cc,0xab,5)==(0x200b,(1,40,30,own,0))
        assert bytes(u.mem_read(fp-0x38,7))==record
        for ext in (False,True):
            for duplicate in range(2+ext):
                u.reg_write(X,0)
                u.mem_write(page+0xddf,bytes([ext]))
                u.mem_write(page+0xe1e,bytes([duplicate]))
                run(0x2598e8,0x2599b0 if ext else 0x2599d8)
                run(0x2599c0 if ext else 0x2599e8,0x2599ec)
                if ext:
                    assert submit(0x2599ec,0xd8,4)==(0x2042,(1,duplicate,0,0))
                else:
                    assert submit(0x2599ec,0xac,2)==(0x200c,(1,duplicate))
        u.reg_write(X+19,loc)
        run(0x24d9c4,0x24d9d4 if own else 0x24d9f0)
        if own:
            run(0x24d9e4,0x24d9e8)
            assert submit(0x24d9e8,0xa5,1)==(0x2005,(loc+1,))
    print('26C5035r stock HCI builders: address type, scan parameters, duplicate flags and address pointer OK')

if __name__=='__main__':
    code=load(sys.argv[1])
    scan_arguments(code)
    assert selector(code,b'H4:POSIX')==(b'H4',b'POSIX',None)
    assert selector(code,b'H4:POSIX:/dev/cu.BLTH')==(b'H4',b'POSIX',b'/dev/cu.BLTH')
    for choice in (None,b'H4BC:POSIX'):
        assert selector(code,choice,check_hci=True)==(b'H4BC',b'POSIX',None)
    for unsupported in (b'H4',b'H4:UNKNOWN',b'UNKNOWN:POSIX'):
        assert selector(code,unsupported) is None
    print('26C5035r arm64e UART, pre-stop and selector errors OK. Same H4BC:POSIX, '
          'post-reset vendor version branch taken by default and skipped with explicit selection.')
