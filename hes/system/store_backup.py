"""Read a local HES Data window backup. No device access or provisioning."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import stat
import struct
import sys
import zlib

from store_history import B, first, stop
from verify_root import require

sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'upstream/drivers/DarwinBoot/Test'))
from packed_ramdisk import regions, seed_identity

PAGES=4194304
LENGTH=(stop-first)*B
ZERO=bytes(B)
ZERO_CHUNK=bytes(1024*B)

def signature(s):
    return s.st_dev,s.st_ino,s.st_size,s.st_mtime_ns,s.st_ctime_ns

def regular(path):
    original=path.lstat()
    require(stat.S_ISREG(original.st_mode),'expected a local regular file without symlinks')
    f=os.fdopen(os.open(path,os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK),'rb')
    if signature(original)!=signature(os.fstat(f.fileno())):
        f.close()
        raise ValueError('input changed during open')
    return f

def seed_key(path):
    with regular(path) as f:
        before=signature(os.fstat(f.fileno()))
        require(0<before[2]<=256*1024**2,'invalid packed seed length')
        blob=f.read()
        require(before==signature(os.fstat(f.fileno())),'seed changed')
    size,extents=regions(blob)
    require(size==PAGES*B,'expected a 16 GiB packed seed')
    return bytes.fromhex(seed_identity(size,extents))

def status(header,key,pages):
    if header==ZERO:return 'zero_header'
    if header[:8]!=b'SHNGDATA':return 'unrecognized'
    version,length,count=struct.unpack_from('<IIQ',header,8)
    if (version,length)!=(1,64) or zlib.crc32(header[:60])!=struct.unpack_from('<I',header,60)[0]:
        return 'damaged_header'
    if count!=pages or header[24:56]!=key:return 'other_size_or_seed'
    return 'matching_header'

def scan(f,key,pages):
    require(len(key)==32 and any(key),'invalid seed identity')
    digest=hashlib.sha256()
    def take(n):
        data=f.read(n)
        require(len(data)==n,'truncated input')
        digest.update(data)
        return data
    header=take(B)
    kind=status(header,key,pages)
    bitmap=take(((pages+8*B-1)//(8*B))*B)
    if pages%(8*B):
        require(not int.from_bytes(bitmap,'little')>>pages,'bitmap outside Data')
    marked=sum(bin(b).count('1') for b in bitmap)
    nonzero=unmarked=0
    earliest=latest=None
    for base in range(0,pages,1024):
        count=min(1024,pages-base)
        data=take(count*B)
        if data==ZERO_CHUNK:continue
        for i in range(count):
            if data[i*B:(i+1)*B]==ZERO:continue
            index=base+i
            if earliest is None:earliest=index
            latest=index
            nonzero+=1
            if not bitmap[index//8] & (1<<(index%8)):unmarked+=1
    require(not f.read(1),'extra bytes after Data')
    return dict(header=kind,all_bytes_zero=(kind=='zero_header' and not marked and not nonzero),
                bitmap_set_bits=marked,nonzero_data_pages=nonzero,
                nonzero_pages_with_clear_bit=unmarked if kind=='matching_header' else None,
                first_nonzero_data_index=earliest,last_nonzero_data_index=latest,
                sha256=digest.hexdigest(),current_occupancy='unknown',write_authorized=False)

def inspect(path,seed,expected=None):
    require(LENGTH==(1+128+PAGES)*B,'window geometry changed')
    with regular(path) as f:
        meta=os.fstat(f.fileno())
        require(meta.st_size==LENGTH,f'expected exactly {LENGTH} bytes, got {meta.st_size}')
        result=scan(f,seed_key(seed),PAGES)
        require(signature(meta)==signature(os.fstat(f.fileno()))==signature(path.lstat()),
                'backup changed during scan')
        if expected is not None:require(expected.lower()==result['sha256'],'backup SHA-256 mismatch')
        result.update(length=LENGTH,expected_sha256_verified=expected is not None,
                      possibly_sparse_or_compressed=meta.st_blocks*512<LENGTH)
        return result

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('backup',type=Path,help='raw Data window only, including header and bitmap')
    parser.add_argument('--seed',type=Path,required=True,help='packed root.img from the intended build')
    parser.add_argument('--sha256',help='independent digest of the window at collection time')
    args=parser.parse_args()
    try:print(json.dumps(inspect(args.backup,args.seed,args.sha256),indent=2))
    except (ValueError,OSError) as error:parser.error(str(error))
