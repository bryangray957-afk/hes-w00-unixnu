#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
out=private/hes-d44
mkdir -p "$out"
fw=private/silicium/Build/hesPkg/DEBUG_CLANGPDB/FV
work=upstream/out/hes/macos-27.3-26C5035r/hes_macos
clang --target=aarch64-none-elf -c hes/scripts/hes-shim.S -o "$out/shim.o"
ld.lld --image-base=0 -Ttext=0 --oformat=binary "$out/shim.o" -o "$out/shim.bin"
python3.14 - <<'PY'
from pathlib import Path
d=Path('private/d44-work/packed').read_bytes()
assert d.startswith(b'HESLZMA1') and len(d)<=0x2600000
Path('private/hes-d44/packed.pad').write_bytes(d.ljust(0x2600000,bytes(1)))
PY
dd if="$fw/SILICIUM_UEFI.fd" of="$out/fd.prefix" bs=1048576 count=1
cat "$out/shim.bin" "$out/fd.prefix" "$out/packed.pad" > "$out/Image"
python3.14 private/silicium/Resources/Scripts/mkbootimg.py --header_version 4 --kernel "$out/Image" --output "$out/candidate.tmp"
python3.14 - "$out" "$fw" "$work" <<'PY'
import sys,struct,subprocess,hashlib
from pathlib import Path
o,f,w=map(Path,sys.argv[1:])
b=(o/'candidate.tmp').read_bytes()
assert b[1580:1584]==(4096).to_bytes(4,"little") and b[-4096:]==bytes(4096)
b=b[:1580]+bytes(4)+b[1584:-4096]
(o/"candidate.tmp").write_bytes(b)
assert int.from_bytes(b[4112:4120],'little') == len(b)-4096
assert b[:8]==b'ANDROID!' and len(b)==0x2702000 and len(b)<(Path('private/boot-input/boot_a.img').stat().st_size)
assert struct.unpack_from('<4I',b,8)==(0x2701000,0,0,1584)
assert struct.unpack_from('<I',b,40)==(4,) and b[4152:4156]==b'ARMd'
assert b[4096:]==(o/'Image').read_bytes()
assert b[8192:0x102000]+bytes([255])*0x200000==(f/'SILICIUM_UEFI.fd').read_bytes()
assert b[0x102000:]==(o/'packed.pad').read_bytes()
assert b[:4160]==Path('private/hes-d11/hes-w00-d11-debug-v4.img').read_bytes()[:4160]
sys.path.insert(0,'hes/scripts')
import hes_lzma as ramdisk
ramdisk.decode(o/'packed.pad',o/'decoded.img')
fat=(o/'decoded.img').read_bytes()
assert fat==(w/'payload/payload.img').read_bytes()
bps,spc,reserved,copies=struct.unpack_from('<HBHB',fat,11)
sectors,spf=struct.unpack_from('<II',fat,32)
assert bps==512 and sectors*bps==len(fat) and spc and not spc&(spc-1)
assert fat[510:512]==b'\x55\xaa' and fat[22:24]==bytes(2) and copies and spf
clusters=(sectors-reserved-copies*spf)//spc
assert clusters>=0xfff5 and (clusters+2)*4<=spf*bps,clusters
print('FAT32 clusters',clusters)
for guid in ['1B64AF87','75CA63AD','9B665204','29B950CF','DCFD1E6D','6B38F7B4']:
 assert guid in (f/'FVMAIN.Fv.txt').read_text().upper(),guid
def get(path):return subprocess.check_output(['mtype','-i',str(o/'decoded.img'),'::EFI/UniXNU/'+path])
import hmac,json
sys.path.insert(0,'upstream/kits/XnuPrelink')
from kc_image import Image
k=get('Payloads/kernel.macho')
d=Path('private/d44-work')
report=json.loads((d/'kernel.json').read_text())
assert k==(d/'kernel.macho').read_bytes() and hashlib.sha256(k).hexdigest()==report['candidate_sha256']
assert report['mapping_complete'] and not report['missing'] and not report['stubbed']
assert b'MD0 FOUND - START STORAGE' in k and b'HFS START OK' in k
root=Image(k)
assert root.kind==12 and all(n in root.entries or n.startswith('com.apple.kpi.') for n in report['closure'])
for n in ['com.apple.security.AppleImage4','com.apple.driver.AppleMobileFileIntegrity','com.apple.kext.CoreTrust']:assert n in root.entries
for name in ['com.apple.kernel','com.apple.kec.corecrypto']:
 s=Image(k,root.entries[name][1]).sections
 def read(sec):
  i=root.offset(sec['va'],sec['size'])
  return k[i:i+sec['size']]
 code,=[read(x) for x in s if x['segment']=='__TEXT_EXEC' and x['name']=='__text']
 seal,=[read(x) for x in s if x['name']=='__fips_hmacs']
 assert hmac.digest(bytes(1),code,'sha256')==seal,name
 print(name,'HMAC OK')
config=get('unixnu.toml')
assert b'HONOR HES-W00 D44' in config and b'use_contiguous_hint=0' in config
assert b'rd=md0' in config and b'initrd = "Payloads/scratch-data.img"' in config
assert 'com.apple.iokit.IOStorageFamily' in root.entries
assert 'com.apple.filesystems.hfs.kext' in root.entries
assert b'PID 1 USER GETPID RECEIVED' in k and b'PID 1 EXEC ERRNO' in k
assert b'IN %u %u %s' in k and b'OUT %u ERR %d %s' in k
assert all(m in k for m in (b'MIB %d %d LEN',b'HANDLER %s',b'LOOKUP %s',b'HANDLER RETURN'))
assert b'AES KAT %u IO' in k and b'NativeAESSoftwareKeysOnly' in k
assert all(m in k for m in (b'IMG4 LOAD',b'IMG4 REQUEST MATCH',b'IMG4 START ENTER',b'IMG4 WAIT'))
assert b'IMAGE4 START ENTER' in k and b'IMAGE4 LOAD %X START' in k
assert b'USER VA MIN MAX' in k and b'KERN VA MIN MAX' in k
assert b'MISS %u %u' in k
assert b'CHILD TEST' in k
assert b'FAULT PC' in k and b'ESR %016llX FAR' in k
assert b'FIRST CALLER FLAGS' in k
assert all(tag in k for tag in (b'TARGET %d', b'DYLD %d', b'MACH LOAD %d'))
assert all(t in k for t in (b'PID2 EXIT',b'GUARD ERR',b'JOB OPEN'))
assert b'FIRST SPAWN ERR' in k
assert b'FORK RESULT' in k and b'ABRT FROM' in k
assert b'PID1 SAMPLE' in k
assert b'PID1 ABORT NS' in k
assert b'PID1 KILL NS' in k and b'PID1 MACH LOAD RESULT' in k
assert all(m in k for m in (b'PID1 MAC RC', b'PID1 RETURN', b'PID1 MACH %u TRAP', b'PID1 BSD'))
disk=get('Payloads/scratch-data.img')
for path in ['stage/sbin/launchd','stage/usr/lib/dyld','stage/usr/lib/libSystem.B.dylib']:
 assert (d/path).read_bytes() in disk
assert get('Payloads/kernel.macho.trustcache')==(d/'trust.bin').read_bytes()
assert b'TrustCache'.ljust(32,bytes(1)) in get('Payloads/kernel.macho.adt')
assert all((d/p).read_bytes() in disk for p in ['stage/usr/libexec/rc.temporaryDataVolume','stage/bin/echo','stage/usr/libexec/xpcproxy','job.plist'])
assert disk==(d/'root.img').read_bytes() and disk[1024:1026]==disk[-1024:-1022]==b'H+'
assert b'RAMDisk'.ljust(32,bytes(1)) in get('Payloads/kernel.macho.adt')
adt=get('Payloads/kernel.macho.adt')
manifest=(d/'ram-manifest.json').read_bytes()
for key,val in [('owner-boot-manifest-domain',b'HES-W00.RAMDiagnostic.v1'+bytes(1)),('boot-manifest-hash',hashlib.sha384(manifest).digest())]:
 field=key.encode().ljust(32,bytes(1))
 assert adt.count(field)==1 and field+struct.pack('<I',len(val))+val in adt
assert json.loads(manifest)['sha384']=={n:hashlib.sha384(data).hexdigest() for n,data in [('kernel.macho',k),('root.img',disk),('trust.bin',get('Payloads/kernel.macho.trustcache'))]}
name='hes-w00-d44-debug-v4.img'
(o/'candidate.tmp').replace(o/name)
(o/'SHA256SUMS').write_text(hashlib.sha256(b).hexdigest()+'  '+name+'\n')
print(len(b),hashlib.sha256(b).hexdigest())
PY
