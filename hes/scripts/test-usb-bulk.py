#!/usr/bin/env python3
"""Run both file utility roles locally without opening any USB service."""
from pathlib import Path
import os, socket, struct, subprocess, tempfile, stat, zlib

src=Path(__file__).with_name('hes-usb.c')
block=32768
payload=block-32
magic=0x31425348
def spawn(side,verb,name,stream=False):
    return subprocess.Popen([tool,verb,name],env=dict(os.environ,HES_TEST_FD=str(side.fileno()),HES_USB_PROGRESS=str(int(stream))),
            pass_fds=[side.fileno()],stdout=subprocess.PIPE,stderr=subprocess.PIPE)
def check(p,code):
    try:
        out,err=p.communicate(timeout=10)
    except subprocess.TimeoutExpired:
        p.kill();p.wait()
        raise
    assert p.returncode==code,(p.returncode,out,err.decode(errors='replace'))
    if not code:assert b'CRC32' in out
def frame(k,size,off=0,data=b'',crc=0):
    return struct.pack('<IIQQII',magic,k,size,off,len(data),crc).ljust(32,b'\0')+data.ljust(payload,b'\0')
def take(sock):
    result=bytearray()
    while len(result)<block:
        piece=sock.recv(block-len(result))
        assert piece
        result.extend(piece)
    return bytes(result)
with tempfile.TemporaryDirectory() as work:
    t=Path(work).resolve()
    tool=t/'test'
    subprocess.run(['xcrun','clang++','-std=c++17','-Wall','-Wextra','-Werror','-fobjc-arc',
                    '-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    src.parents[1]/'tests/connector.mm','-framework','Foundation','-o',tool],check=True)
    subprocess.run([tool],check=True)
    window=['-DHES_USB_WINDOW','-fobjc-arc','-Wno-unused-parameter',src.with_name('hes-usb-window.m'),'-framework','AppKit']
    for flags in ([*window,'-DHES_USB_GUEST','-framework','IOKit','-target','arm64e-apple-macos27.0'],
                  [*window,'-framework','IOKit','-framework','CoreFoundation'],
                  ['-DHES_USB_REPLAY','-fsanitize=address,undefined','-fno-sanitize-recover=all']):
        subprocess.run(['xcrun','clang','-std=gnu17','-O1','-Wall','-Wextra','-Werror',src,'-lz',
                       *flags,'-o',tool],check=True)
    a=t/'源 文件';b=t/'接收 文件'
    for n in [0,1,63,64,512,1024,payload-1,payload,payload+1,payload*2,2**20+183]:
        data=os.urandom(n);a.write_bytes(data)
        x,y=socket.socketpair()
        with x,y:
            send=spawn(x,'send',a)
            receive=spawn(y,'receive',b)
        check(send,0);check(receive,0)
        assert b.read_bytes()==data and stat.S_IMODE(b.stat().st_mode)==0o600
        assert a.read_bytes()==data
        a.unlink()
        a,b=b,a
    a,b=b,a
    # After the last swap only b exists.
    saved=b.read_bytes()
    for kind in ('truncated','crc','order','size','type','late','replace','huge'):
        part=b'abc'
        crc=zlib.crc32(part)
        x,y=socket.socketpair()
        with x,y:
            x.settimeout(5)
            p=spawn(y,'receive',a)
            x.sendall(frame(1,(1<<64)-1 if kind=='huge' else 3))
            if kind!='huge':
                assert take(x)==frame(2,3)
                packet=frame(1 if kind=='type' else 3,4 if kind=='size' else 3,
                             1 if kind=='order' else 0,part,0 if kind=='crc' else crc)
                x.sendall(packet[:980] if kind=='truncated' else packet)
                if kind=='late':x.sendall(frame(4,3,3,crc=0))
                if kind=='replace':
                    a.write_bytes(b'preserve')
                    x.sendall(frame(4,3,3,crc=crc))
        check(p,1)
        if kind=='replace':
            assert a.read_bytes()==b'preserve'
            a.unlink()
        else:assert not a.exists()
        assert not list(t.glob('*.hes.*'))
    x,y=socket.socketpair()
    with x,y:
        one=spawn(x,'send',b,True)
        two=spawn(y,'receive',a,True)
    for job in (one,two):
        rows,errors=job.communicate(timeout=10)
        assert not job.returncode and not any(s in rows for s in (os.fsencode(a),os.fsencode(b))),errors
        events=[line.split() for line in rows.splitlines()]
        assert all(len(e)==3 and e[0]==b'HES' and int(e[1])==len(saved) for e in events)
        pos=[int(e[2]) for e in events]
        assert pos==sorted(pos) and pos[0]==0 and pos[-1]==len(saved)
    assert a.read_bytes()==saved
    a.unlink()
    x,y=socket.socketpair()
    with x,y:
        x.settimeout(5)
        task=spawn(y,'receive',a,True)
        x.sendall(frame(1,1000))
        assert take(x)==frame(2,1000)
        task.terminate()
        check(task,1)
        assert not a.exists() and not list(t.glob('*.hes.*'))
    a.symlink_to(b)
    x,y=socket.socketpair()
    with x,y:
        for op,f in (('receive',b),('receive',a),('send',a),('send',t)):
            check(spawn(y,op,f),2)
    assert b.read_bytes()==saved
print("HES USB file transport: 11 boundary sizes, CRC32, interruption, bad records and no overwrite OK")
