#!/usr/bin/env python3
"""Run both file utility roles locally without opening any USB service."""
from pathlib import Path
import hmac, os, socket, struct, subprocess, tempfile, stat, zlib

src=Path(__file__).with_name('hes-usb.c')
block=32768
payload=block-64
magic=0x32425348
key=os.urandom(32)
def mac(secret,data):return hmac.digest(secret,data,'sha256')
def spawn(side,verb,name,stream=False,infer=False):
    return subprocess.Popen([tool,verb,name],env=dict(os.environ,HES_TEST_FD=str(side.fileno()),HES_USB_PROGRESS=str(int(stream)),HES_USB_AUTOTYPE=str(int(infer))),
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
    packet=struct.pack('<IIQQII',magic,k,size,off,len(data),crc)+data.ljust(payload,b'\0')
    return packet+mac(session,packet)
def handshake(sock):
    client=os.urandom(32)
    sock.sendall(struct.pack('<II',magic,256).ljust(32,b'\0')+client+bytes(block-64))
    proof=take(sock)
    assert struct.unpack_from('<II',proof)==(magic,257)
    secret=mac(key,b'HESUSBv2'+client+proof[32:64])
    assert hmac.compare_digest(proof[-32:],mac(secret,proof[:-32]))
    return secret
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
    header=t/'pair.h'
    header.write_text('#define HES_USB_PAIR_BYTES {'+','.join(map(str,key))+'}\n')
    subprocess.run(['xcrun','clang++','-std=c++17','-Wall','-Wextra','-Werror','-fobjc-arc',
                    '-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    src.parents[1]/'tests/connector.mm','-framework','Foundation','-o',tool],check=True)
    subprocess.run([tool],check=True)
    subprocess.run(['xcrun','clang','-std=gnu17','-Wall','-Wextra','-Werror',
                    '-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    src.parents[1]/'tests/usb-host-ready.c','-framework','IOKit',
                    '-framework','CoreFoundation','-o',tool],check=True)
    mock=subprocess.run([tool],stderr=subprocess.PIPE,check=True)
    assert mock.stderr.count('USB 接口未就绪'.encode())==11
    window=['-DHES_USB_WINDOW','-fobjc-arc','-Wno-unused-parameter',src.with_name('hes-usb-window.m'),'-framework','AppKit']
    for flags in ([*window,'-DHES_USB_GUEST','-framework','IOKit','-target','arm64e-apple-macos27.0'],
                  [*window,'-framework','IOKit','-framework','CoreFoundation'],
                  ['-DHES_USB_REPLAY','-fsanitize=address,undefined','-fno-sanitize-recover=all']):
        subprocess.run(['xcrun','clang','-std=gnu17','-O1','-Wall','-Wextra','-Werror','-include',header,src,'-lz',
                       *flags,'-o',tool],check=True)
    a=t/'源 文件';b=t/'接收 文件'
    for fd in (None,'','invalid','-1','1','2','4a',str(1<<40)):
        env={} if fd is None else {'HES_TEST_FD':fd}
        res=subprocess.run([tool,'receive',a],env=env,capture_output=True,timeout=5)
        assert res.returncode==1 and not a.exists()
    # Empty MACs, a mismatched pairing, a modified data record (even with a
    # valid CRC), stale proof and legacy frames must never publish a file.
    stale=None
    for why in ('wrong','tamper','replay','v1'):
        x,y=socket.socketpair()
        with x,y:
            x.settimeout(5)
            job=spawn(y,'receive',a)
            if why=='v1':x.sendall(struct.pack('<II',0x31425348,1).ljust(block,b'\0'))
            else:
                session=handshake(x)
                hello=frame(1,3)
                if why=='wrong':x.sendall(hello[:-32]+mac(os.urandom(32),hello[:-32]))
                if why=='tamper':
                    stale=hello
                    x.sendall(hello)
                    assert take(x)==frame(2,3)
                    bad=frame(3,3,data=b'abc',crc=zlib.crc32(b'abc'))
                    x.sendall(bad[:-1]+bytes([bad[-1]^1]))
                if why=='replay':x.sendall(stale)
        check(job,1)
        assert not a.exists() and not list(t.glob('*.hes.*'))
    # No length or payload is sent to an unauthenticated receiver.
    a.write_bytes(b'sensitive')
    x,y=socket.socketpair()
    with x,y:
        x.settimeout(5)
        job=spawn(y,'send',a)
        challenge=take(x)
        assert struct.unpack_from('<IIQQ',challenge)==(magic,256,0,0)
        assert b'sensitive' not in challenge
        x.sendall(struct.pack('<II',magic,257).ljust(block,b'\0'))
        check(job,1)
    a.unlink()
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
            session=handshake(x)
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
        session=handshake(x)
        x.sendall(frame(1,1000))
        assert take(x)==frame(2,1000)
        task.terminate()
        check(task,1)
        assert not a.exists() and not list(t.glob('*.hes.*'))
    # Replay the .mp4 produced by AVAssetWriter and named/unnamed files.
    mp4=bytes.fromhex('0000001c')+b'ftypmp42'+bytes.fromhex('00000001')+b'isommp41mp42'
    for content,ext in ((mp4,'mp4'),(mp4.replace(b'mp42',b'qt  '),'mov'),
                        (b'\x89PNG\r\n\x1a\n','png'),(b'\xff\xd8\xff\xe0','jpg'),
                        (b'%PDF-1.7','pdf'),(b'PK\x03\x04',None),(mp4[:16],None),
                        (mp4.replace(b'mp42',b'xxxx'),None),(b'#!/bin/zsh',None)):
        for explicit in (False,True):
            dest=a.with_suffix('.keep') if explicit else a
            inferred=ext and not explicit
            actual=dest.with_suffix('.'+ext) if inferred else dest
            source=t/'send';source.write_bytes(content)
            x,y=socket.socketpair()
            with x,y:
                one=spawn(x,'send',source)
                two=spawn(y,'receive',dest,True,True)
            check(one,0);rows,err=two.communicate(timeout=5)
            assert not two.returncode and actual.read_bytes()==content,(rows,err)
            assert (b'HES_TYPE ' in rows)==bool(inferred) and os.fsencode(dest) not in rows
            if inferred:assert not dest.exists()
            actual.unlink();source.unlink()
    existing=a.with_suffix('.mp4')
    existing.write_bytes(b'preserve')
    source=t/'send';source.write_bytes(mp4)
    x,y=socket.socketpair()
    with x,y:
        one=spawn(x,'send',source)
        two=spawn(y,'receive',a,True,True)
    check(two,1);check(one,1)
    assert existing.read_bytes()==b'preserve' and not a.exists() and not list(t.glob('*.hes.*'))
    print("HES USB touch receive: local suffix, known headers, ambiguous types, explicit names and exclusive publish OK")
    a.symlink_to(b)
    x,y=socket.socketpair()
    with x,y:
        for op,f in (('receive',b),('receive',a),('send',a),('send',t)):
            check(spawn(y,op,f),2)
    assert b.read_bytes()==saved
print("HES USB file transport: paired HSB2, wrong key, replay, tamper, legacy rejection, 11 boundary sizes, CRC32, interruption, bad records and no overwrite OK")
