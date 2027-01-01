"""HES FAT sector store. Each chunk is an independent known-size LZMA stream."""
import lzma, os, struct
from concurrent.futures import ThreadPoolExecutor
MAGIC=b'HESLZMA1'
SIZE=4*1024*1024
# Only the compressed store is present on disk. The daily loader zeroes
# the unused part of its larger EFI allocation before starting the FD.
DAILY_STORED=56*1024*1024
DAILY_RESERVED=76*1024*1024
LEGACY_STORED=38*1024*1024
def stored_bytes(daily):
    if daily and os.getenv("HES_EXTERNAL_SEED")=="1":
        assert os.getenv("HES_ALB_DAILY")=="1" and os.getenv("HES_EXTERNAL_ADSP")!="1"
        return LEGACY_STORED
    if daily and os.getenv("HES_EXTERNAL_ADSP")=="1":
        assert os.getenv("HES_ALB_DAILY")=="1"
        return 48<<20
    if daily and os.getenv('HES_COMPACT_MENU')=='1':
        return LEGACY_STORED
    return DAILY_STORED if daily else LEGACY_STORED
def reserved_bytes(daily):
    # The YkNyaZ entry copies only what is present and never zeroes a tail.
    if daily and any(os.getenv(k)=='1' for k in ('HES_YK_DAILY','HES_ALB_DAILY')):
        assert os.getenv('HES_COMPACT_MENU')!='1' and os.getenv('HES_BOOT_MENU')!='1'
        return stored_bytes(True)
    return DAILY_RESERVED if daily else LEGACY_STORED
def image_bytes(daily):
    return 4096+1024*1024+stored_bytes(daily)

def compress(data):
    stream=lzma.compress(data,format=lzma.FORMAT_ALONE,preset=6)
    if os.getenv('HES_DAILY')=='1' and len(stream)>100000:
        code=lzma.compress(data,format=lzma.FORMAT_ALONE,filters=[
            dict(id=lzma.FILTER_LZMA1,preset=6,lc=1,lp=2,pb=2)])
        stream=min((stream,code),key=len)
    elif os.getenv('HES_METAL')=='1' and len(stream)>100000:
        # Kernel code benefits from 4-byte alignment. Packed data often
        # prefers fewer position bits. UEFI allocates 64 KiB of scratch.
        # Even 32-bit probabilities fit: (1984 + (768 << 4)) * 4 = 57088.
        modes = ((1,2,2),(2,2,2),(4,0,0),(4,0,2))
        if os.getenv('HES_LARGE_UI') == '1':
            modes += ((3,0,0),(3,0,2),(2,0,0),(0,2,2))
        if os.getenv('HES_RETINA_TRIAL') == '1' or os.getenv('HES_TABLET_UI') == '1':
            modes += ((1,0,0),(2,1,1),(1,2,0),(0,0,0))
        for lc,lp,pb in modes:
            candidate=lzma.compress(data,format=lzma.FORMAT_ALONE,filters=[
                dict(id=lzma.FILTER_LZMA1,preset=6|lzma.PRESET_EXTREME,lc=lc,lp=lp,pb=pb)])
            if len(candidate)<len(stream):
                stream=candidate
        if os.getenv('HES_TABLET_UI') == '1':
            # Reuse the best literal model and try shorter match searches.
            # Retain only improvements, with the same UEFI dictionary budget.
            lc,lp,pb=stream[0]%9,stream[0]//9%5,stream[0]//45
            for length,depth,position in ((273,512,1),(64,256,pb),(32,64,pb),
                                           (48,128,pb),(96,256,pb),(128,512,pb)):
                candidate=lzma.compress(data,format=lzma.FORMAT_ALONE,filters=[
                    dict(id=lzma.FILTER_LZMA1,preset=6|lzma.PRESET_EXTREME,
                         lc=lc,lp=lp,pb=position,nice_len=length,depth=depth)])
                if len(candidate)<len(stream):
                    stream=candidate
    return stream[:5]+struct.pack('<Q',len(data))+stream[13:]
def encode(src,dest,*,compact=False):
    size=src.stat().st_size
    assert size==(224 if os.getenv('HES_DAILY')=='1' else 192)*1024**2
    count=size//SIZE
    magic=MAGIC
    if compact:
        import hes_bcj
        assert count==56 and stored_bytes(True)==LEGACY_STORED
        magic=hes_bcj.MAGIC
    with src.open('rb') as f, dest.open('wb') as out, ThreadPoolExecutor(4) as pool:
        out.write(struct.pack('<8sQII',magic,size,SIZE,count))
        out.write(bytes(8*count))
        entries=[]
        blocks=iter(lambda:f.read(SIZE),b'')
        if compact:
            chunks=pool.map(hes_bcj.compress_block,enumerate(blocks))
        else:
            chunks=((0,c) for c in pool.map(compress,blocks))
        for flag,chunk in chunks:
            entries.append((out.tell(),len(chunk)|flag))
            out.write(chunk)
            out.write(bytes(-out.tell()%8))
        assert len(entries)==count
        if compact:
            assert out.tell()<=LEGACY_STORED
            out.truncate(LEGACY_STORED)
        out.seek(24)
        for entry in entries:
            out.write(struct.pack('<II',*entry))
def decode(src,dest):
    data=src.read_bytes()
    magic,size,block,count=struct.unpack_from('<8sQII',data)
    compact=magic!=MAGIC
    assert count in (48,56) and block==SIZE and size==count*SIZE
    if compact:
        import hes_bcj
        assert magic==hes_bcj.MAGIC and count==56 and len(data)==LEGACY_STORED
    cursor=24+count*8
    with dest.open('wb') as out:
        for i in range(count):
            pos,n=struct.unpack_from('<II',data,24+i*8)
            filtered=compact and bool(n & hes_bcj.FLAG)
            if filtered:
                n &= ~hes_bcj.FLAG
            assert pos==cursor and 13<n<=len(data)-pos
            assert struct.unpack_from('<Q',data,pos+5)[0]==SIZE
            block=lzma.decompress(data[pos:pos+n],format=lzma.FORMAT_ALONE)
            assert len(block)==SIZE
            if filtered:
                block=hes_bcj.transform(block, encode=False)
            out.write(block)
            cursor=(pos+n+7)&~7
        assert not any(data[cursor:])
