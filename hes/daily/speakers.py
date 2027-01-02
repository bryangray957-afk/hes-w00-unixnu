"""Convert only the two stock .117 FS19v4 init and MUSIC lists to constants.
Never interpret register writes from a file on the guest."""
from pathlib import Path
from hashlib import sha256
from struct import unpack_from
stock=Path(__file__).resolve().parents[2]/'private/hes-android/stock-117/tree'
channels=((0x51,'bc43d8617aac8ff419047edc6edc8118030acd0a5f8d554334e67051937a860f'),
          (0x50,'b73d4591325de97ac154166ecfeb86b98ec944f327caa98d8ffa5c32862c06c8'))

def table(b,pos):
    limit=pos+2+unpack_from('<H',b,pos)[0]
    pos+=2
    assert limit<=0x1e3
    ops=[]
    while pos<limit:
        if b[pos]==0xfd:
            reg,value,mask=unpack_from('<BHH',b,pos+1)
            pos+=6
        else:
            reg,value=unpack_from('<BH',b,pos)
            mask=0xffff
            pos+=3
        assert reg not in (0x10,0x11) and reg<0xfd and mask
        ops.append((reg,value,mask))
    assert pos==limit
    return ops

def read(channel,b):
    address,digest=channels[channel-1]
    if sha256(b).hexdigest()!=digest:raise ValueError('FS192x board image mismatch')
    assert len(b)==526 and b[14]==0x55
    assert unpack_from('<HH',b,16)==(address,channel)
    assert b[32:36]==b'INDX' and b[0x5e:0x62]==b'SCEN' and b[0x94:0x98]==b'REGR'
    assert b[0x1f5:0x1fa]==b'MUSIC'
    init=table(b,0x94+unpack_from('<H',b,0x66)[0])
    music=table(b,0x94+unpack_from('<H',b,0x6e)[0])
    assert len(init)==35 and len(music)==16
    assert (0x17,0x9803|(channel<<3),0xffff) in init
    return init,music

def generate(dest):
    import os
    with (dest/'HesFsTables.h').open('w') as f:
        f.write('#pragma once\nnamespace fs19 {\nstruct Reg {uint8_t id;uint16_t value,mask;};\n')
        if os.getenv('HES_PUBLIC_CI')=='1':
            f.write('#define HES_PUBLIC_CI_NO_FS_TABLES 1\n')
            for n in (1,2):
                f.write(f'constexpr Reg init{n}[1]={{{{0,0,0}}}};\nconstexpr Reg music{n}[1]={{{{0,0,0}}}};\n')
            f.write('}\n')
            return
        for n in (1,2):
            init,music=read(n,(stock/f'odm/firmware/fs19xx-{n}-CH{n}.bin').read_bytes())
            for name,ops in (('init',init),('music',music)):
                f.write(f'constexpr Reg {name}{n}[]={{\n')
                for op in ops:f.write('    {0x%02x,0x%04x,0x%04x},\n'%op)
                f.write('};\n')
        f.write('}\n')
if __name__=='__main__':
    import sys
    generate(Path(sys.argv[1]))
