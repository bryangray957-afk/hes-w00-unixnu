"""HES-W00 Android read-only window check. No device commands without --live-read."""
import argparse
import hashlib
import json
import re
import subprocess
import sys
from pathlib import Path

from check256 import ADB
from store_history import B, begin, end, first, stop, gpt, run
from store_backup import LENGTH, PAGES, ZERO_CHUNK, scan, seed_key
from verify_root import require, image

OFFSET=first-begin
COUNT=stop-first
CHUNK=8192
DEVICE='/dev/block/sda65'
GUARD="""set -e
getprop ro.product.model
id -u
readlink -f /dev/block/by-name/unixnu
cat /sys/class/block/sda/queue/logical_block_size /sys/class/block/sda/size
cat /sys/class/block/sda65/start /sys/class/block/sda65/size
grep '^PARTUUID=' /sys/class/block/sda65/uevent
dev=$(cat /sys/class/block/sda65/dev)
test -n "$dev"
holders=$(ls -A /sys/class/block/sda65/holders)
test -z "$holders"
for m in /proc/self/mountinfo /proc/1/mountinfo; do
  awk -v d="$dev" '$3==d || index($0,"sda65") || index($0,"by-name/unixnu") {bad=1} END {exit (bad || !NR)}' "$m"
done
cat /proc/sys/kernel/random/boot_id
echo checked"""
EXPECTED=['HES-W00','0',DEVICE,str(B),'997097472',str(begin*8),str((end-begin)*8),
          'PARTUUID=9c30cab1-655f-4d25-8314-3a7a190cdd87']

def adb(cmd,timeout=60):
    # shell -T returns remote exit status. Keep stderr out of binary reads.
    return subprocess.check_output(ADB[:3]+['shell','-T',cmd],timeout=timeout,stderr=subprocess.PIPE)

def dd(dev,offset,count):
    require(type(offset) is int and type(count) is int,'invalid block index')
    if dev==DEVICE:
        require((offset,count)==(0,1) or OFFSET<=offset<offset+count<=OFFSET+COUNT,'outside Data')
    else:
        require(dev=='/dev/block/sda' and (offset,count) in ((0,6),(124636672,512)),'outside GPT')
    return f'busybox dd if={dev} bs=4096 skip={offset} count={count} iflag=direct'

def read(send,device,lba,n):
    data=send(dd(device,lba,n))
    require(len(data)==n*B,'incorrect block transfer length')
    return data

def guard(send):
    fields=send(GUARD).decode('ascii').splitlines()
    require(len(fields)==len(EXPECTED)+2 and fields[:-2]==EXPECTED and fields[-1]=='checked'
            and re.fullmatch('[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}',fields[-2]),'identity or mount check failed')
    primary=read(send,'/dev/block/sda',0,6)
    backup=read(send,'/dev/block/sda',124636672,512)
    gpt(primary,backup)
    for name,data in [('primary',primary),('backup',backup)]:
        require(data==(run/'postboot'/f'new-{name}.bin').read_bytes(),'GPT no longer matches saved layout')
    with image.open('rb') as f:root=f.read(B)
    require(root.startswith(b'SHNGROOT') and read(send,DEVICE,0,1)==root,'root header changed')
    return fields[-2]

def zero_digest():
    h=hashlib.sha256()
    full,tail=divmod(LENGTH,len(ZERO_CHUNK))
    for _ in range(full):h.update(ZERO_CHUNK)
    h.update(ZERO_CHUNK[:tail])
    return h.hexdigest()

class WindowReader:
    def __init__(self,send):
        self.send=send
        self.pos=0
        self.buf=memoryview(b"")
    def read(self,n):
        require(0<n<=CHUNK*B,'invalid scan read')
        if len(self.buf)<n and self.pos<COUNT:
            step=min(CHUNK,COUNT-self.pos)
            self.buf=memoryview(bytes(self.buf)+read(self.send,DEVICE,OFFSET+self.pos,step))
            self.pos+=step
        result,self.buf=self.buf[:n],self.buf[n:]
        return bytes(result)

def digest_command():
    # fd 3 carries dd statistics only. Block bytes go directly to sha256sum.
    return ('set -o pipefail || exit 1\nexport LC_ALL=C\nexec 3>&1\n'
            +dd(DEVICE,OFFSET,COUNT)+' 2>&3 | sha256sum')

def parse_digest(raw,count):
    # dd can exit successfully at EOF before count. Require both full record
    # totals, including zero partial blocks, independently of the hash.
    lines=raw.splitlines()
    for direction in (b'in',b'out'):
        rows=[x for x in lines if b'records '+direction in x]
        require(rows==[str(count).encode()+b'+0 records '+direction],
                'missing or incomplete dd record count')
    hashes=[x[:64] for x in lines if re.fullmatch(rb'[0-9a-f]{64}\s+-\s*',x)]
    require(len(hashes)==1,'malformed remote digest')
    return hashes[0].decode('ascii')

def collect(send,detail_key=None):
    require(OFFSET==62652287 and COUNT==4194433 and COUNT*B==LENGTH,'layout mismatch')
    boot=guard(send)
    digest=parse_digest(send(digest_command(),timeout=1200),COUNT)
    zero=digest==zero_digest()
    result=dict(all_bytes_zero=zero,sha256=digest,bytes_requested=LENGTH,bytes_read=COUNT*B,
                write_authorized=False,ownership='unknown',detail_verified=False)
    if detail_key is not None:
        require(guard(send)==boot,'reboot during digest')
        inspected=scan(WindowReader(send),detail_key,PAGES)
        require(inspected['sha256']==digest and inspected['all_bytes_zero']==zero,'scan mismatch')
        result.update(inspected,detail_verified=True)
    require(guard(send)==boot,'reboot during capture')
    return result

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--live-read',action='store_true',help='perform read-only Android checks')
    p.add_argument('--detail-seed',type=Path,help='also stream the window to memory and check against packed root.img')
    args=p.parse_args()
    if not args.live_read:
        print('Offline. No ADB calls. Window bytes:',LENGTH)
        sys.exit(0)
    try:
        key=seed_key(args.detail_seed) if args.detail_seed else None
        print(json.dumps(collect(adb,key),indent=2))
    except (OSError,ValueError,subprocess.SubprocessError) as err:
        p.error('capture incomplete: '+str(err))
