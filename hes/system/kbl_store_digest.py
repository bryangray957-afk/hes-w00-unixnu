"""HES KBL native VFS only. Block device is exclusively an input."""
import argparse,fcntl,hashlib,json,os,re,secrets,subprocess,time
from pathlib import Path
from check256 import ADB
from verify_root import image,require,work
from store_history import first,begin,stop,B,end

PART='/dev/block/by-name/unixnu'
START=first-begin
LIMIT=stop-begin

def shell(cmd):
    return subprocess.check_output(ADB[:3]+['shell','-T',cmd],timeout=90,stderr=subprocess.PIPE).decode('ascii').strip()

def guard(send):
    require('KBL native VFS' in send('help'),'KBL only')
    require(send('mount')=='','unexpected mounts')
    require(send('ls /')=='dev/','unexpected KBL root contents')
    for name,n in [('unixnu',end-begin),('userdata',begin-4573184),('efisp',17408)]:
        require(send('stat /dev/block/by-name/'+name)==f'type=block size={n*B}','wrong partition geometry')
    require((START,LIMIT)==(62652287,66846720),'wrong bounds')

def chunk(send,offset,count):
    require(type(offset)==type(count)==int and 0<count<=8192,'chunk size')
    require((offset,count)==(0,1) or START<=offset<offset+count<=LIMIT,'read bounds')
    return _digest(send,offset,count)

def external_chunk(send,offset,count):
    # M6sKO1 only, exact padded sidecar range relative to unixnu.
    require(type(offset)==type(count)==int and 0<count<=4096,'external chunk size')
    require(5242880<=offset<offset+count<=5242880+62717952//B,'external bounds')
    return _digest(send,offset,count)

def _digest(send,offset,count):
    path='/hescheck'+secrets.token_hex(8)
    require(re.fullmatch('/hescheck[0-9a-f]{16}',path),'temporary path')
    require(send('ls /')=='dev/','root changed')
    try:
        send(f'dd if={PART} of={path} bs=4096 skip={offset} count={count}')
        info=send('stat '+path)
        require(info==f'type=file size={count*B}','temporary length: '+info)
        row=send('sha256sum '+path)
        require(re.fullmatch('[0-9a-f]{64} +'+path,row),'digest format')
        return row[:64]
    finally:
        if path[1:] in send('ls /').splitlines():
            send('rm '+path)
        require(send('ls /')=='dev/','check temporary cleanup')

def header(send):
    guard(send)
    with image.open('rb') as f:data=f.read(B)
    require(len(data)==B and data.startswith(b'SHNGROOT') and hashlib.sha256(data[:4064]).digest()==data[4064:],'local header')
    require(chunk(send,0,1)==hashlib.sha256(data).hexdigest(),'root header mismatch')

def scan(send,step,log):
    require(type(step)==int and 0<step<=8192,'invalid step')
    header(send)
    zero={}
    mismatches=0
    blocks=0
    start=time.monotonic()
    for off in range(START,LIMIT,step):
        n=min(step,LIMIT-off)
        if n not in zero:zero[n]=hashlib.sha256(bytes(n*B)).hexdigest()
        if blocks and blocks%65536==0:guard(send)
        digest=chunk(send,off,n)
        match=digest==zero[n]
        mismatches+=int(not match)
        blocks+=n
        print(json.dumps(dict(offset=off,count=n,sha256=digest,zero=match)),file=log,flush=True)
        if off==START or blocks%65536==0 or off+n==LIMIT:
            print(blocks,'of',LIMIT-START,'blocks, nonzero chunks',mismatches,'seconds',round(time.monotonic()-start,1),flush=True)
    header(send)
    require(blocks==4194433,'short scan')
    print(json.dumps(dict(complete=True,blocks=blocks,all_chunks_zero=not mismatches,nonzero_chunks=mismatches,
                          write_authorized=False,ownership='unknown')),file=log,flush=True)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--check-root',action='store_true')
    p.add_argument('--scan',type=Path,help='new local JSONL report')
    p.add_argument('--blocks',type=int,default=4096)
    args=p.parse_args()
    os.umask(0o077)
    if args.check_root or args.scan:
        with (work.parent/'fastboot-lab/lock').open('r') as lock:
            fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
            if args.scan:
                with args.scan.open('x') as log:scan(shell,args.blocks,log)
            else:
                header(shell)
                print('KBL root SHA-256 matches')
