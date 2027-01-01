from page_hashes import generate
from pathlib import Path
import tempfile,re,hashlib
work=Path(__file__).resolve().parents[2]/'private/d105-work'
with tempfile.TemporaryDirectory() as d:
    p=Path(d)/'pins'
    generate(p)
    pins=bytes.fromhex(''.join(re.findall(r'\\x(..)',p.read_text())))
assert len(pins)==(61774592-57510656)//512*32
with (work/'hes-system.shngroot').open('rb') as f:
    for first,end,table in [(57510656,61049088,61774592),(61049088,61761280,61802240),(61761280,61774592,61807872)]:
        for lba in (first,first+127,first+128,first+511,first+512,end-1):
            pin=(lba-57510656)//512*32
            f.seek((table-57510400+4*((lba-first)//512))*4096)
            data=f.read(16384)
            assert hashlib.sha256(data).digest()==pins[pin:pin+32]
            f.seek((lba-57510400)*4096)
            block=f.read(4096)
            at=(lba-first)%512*32
            assert hashlib.sha256(block).digest()==data[at:at+32]
            assert hashlib.sha256(bytes([block[0]^1])+block[1:]).digest()!=data[at:at+32]
print('18 window/head/tail/stride and corruption tests OK')
