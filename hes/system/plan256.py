"""HES-W00 offline GPT simulation. Never emits a disk image or writes a device."""
import json
from pathlib import Path
from struct import unpack_from, pack_into
from uuid import UUID
from zlib import crc32

root = Path(__file__).resolve().parents[2] / 'private/d105-work/android-d522hx2j'
B = 4096
cut = 256 * 2**30 // B
start = 124619264 - cut

def check(ok):
    if not ok:
        raise ValueError("GPT validation failed")

def validate(h, a, index):
    sig, rev, size, crc, zero, here, other, lo, hi, guid, table, count, width, ac = unpack_from('<8s4I4Q16sQ3I', h)
    check((sig, rev, size, zero, lo, hi, width) == (b'EFI PART',65536,92,0,6,124636671,128))
    check((here, other, table) == [(1,124637183,2),(124637183,1,124636672)][index])
    check(crc32(h[:16]+bytes(4)+h[20:size]) == crc)
    check(count*width == len(a) and crc32(a) == ac)
    check(table+len(a)//B <= (here if index else lo))
    parts = {}
    for i in range(count):
        e = a[i*128:i*128+128]
        if not any(e):
            continue
        left, right = unpack_from('<QQ', e, 32)
        check(lo <= left <= right <= hi)
        check(all(right < x or left > y for _,x,y in parts.values()))
        parts[i+1] = (e[56:].decode('utf-16le').rstrip(chr(0)),left,right)
    return guid, parts

def simulate(index):
    prefix = 'gpt_sda_' + ['primary','backup'][index]
    h,a = [bytearray((root/(prefix+s+'.bin')).read_bytes()) for s in ('_header','_entries')]
    guid, old = validate(h,a,index)
    check(len(a)==8192 and len(old)==64)
    check(old[63]==('userdata',4573184,124619263) and old[64]==('efisp',124619264,124636671))
    original = bytes(a)
    a.extend(bytes(8192))
    pack_into('<Q',a,62*128+40,start-1)
    # Placeholder identifiers for layout tests only.
    pack_into('<16s16sQQ',a,8192,UUID(int=1).bytes_le,UUID(int=2).bytes_le,start,start+cut-1)
    a[8248:8260]='unixnu'.encode('utf-16le')
    check(a[:7976]==original[:7976] and a[7984:8192]==original[7984:])
    pack_into('<I',h,16,0)
    pack_into('<III',h,80,128,128,crc32(a))
    pack_into('<I',h,16,crc32(h[:92]))
    disk, new = validate(h,a,index)
    check(disk==guid and new=={**old,63:('userdata',4573184,start-1),65:('unixnu',start,124619263)})
    return disk, a, new

if __name__ == '__main__':
    primary = simulate(0)
    check(primary == simulate(1))
    print(json.dumps(dict(simulation_only=True, sector_bytes=B, userdata_bytes=(start-4573184)*B,
                          partitions={i:primary[2][i] for i in (16,63,64,65)}),indent=2))
