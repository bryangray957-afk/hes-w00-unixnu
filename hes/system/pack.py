"""Local SHNGROOT v2 container, no device offsets, Data partition or device writes."""
from policies import images,p,work,json,hashlib
import struct,shutil
M=1<<20
def align(n):return (n+M-1)//M*M
parts=list(images.items())+[(n+'.vroot',work/f'build/verified-root-{n}/hashes.bin') for n in images]
audit=json.loads((work/'graphics.json').read_text())
out=work/'hes-system.shngroot'
temp=out.with_suffix('.partial')
total=M+sum(align(f.stat().st_size) for _,f in parts)
if shutil.disk_usage(work).free<total+5*1024**3:raise SystemExit('insufficient free space')
header=bytearray(4096)
struct.pack_into('<8sIIQ',header,0,b'SHNGROOT',2,len(parts),total)
entries=[]
with temp.open('xb') as target:
    target.truncate(total)
    pos=M
    for i,(n,f) in enumerate(parts):
        size=f.stat().st_size
        target.seek(pos)
        digest=hashlib.sha256()
        with f.open('rb') as src:
            while chunk:=src.read(8*M):
                digest.update(chunk)
                target.write(chunk)
        assert target.tell()==pos+size
        if n in images:
            block,flags=512,1
            verification=json.loads((work/'policies'/n/'verification.json').read_text())
            assert verification['volume_uuid']==audit[n]['uuid']
            assert verification['image_sha256']==digest.hexdigest()==p['root'][n.lower()+'_image_sha256']
        else:
            block,flags=4096,3
            policy=(work/'build'/('verified-root-'+n[:-6])/'manifest.bin').read_bytes()
            assert hashlib.sha256(policy[544:]).digest()==digest.digest()
        struct.pack_into('<32sQQII32s',header,24+i*128,n.encode(),pos,size,block,flags,digest.digest())
        entries.append(dict(name=n,offset=pos,bytes=size,sha256=digest.hexdigest()))
        print(n,size,hex(pos),flush=True)
        pos+=align(size)
    assert pos==total
    header[4064:]=hashlib.sha256(header[:4064]).digest()
    target.seek(0)
    target.write(header)
with temp.open('rb') as src:
    h=src.read(4096)
    assert h==header and h[4064:]==hashlib.sha256(h[:4064]).digest()
    for i,e in enumerate(entries):
        name,pos,size,block,flags,digest=struct.unpack_from('<32sQQII32s',h,24+128*i)
        assert name.rstrip(b'\0').decode()==e['name'] and pos%M==0 and pos+size<=total
        src.seek(pos)
        sha=hashlib.sha256()
        while size:
            chunk=src.read(min(8*M,size))
            if not chunk:raise EOFError()
            sha.update(chunk)
            size-=len(chunk)
        assert sha.digest()==digest
temp.replace(out)
(work/'layout.json').write_text(json.dumps(dict(format='SHNGROOT v2',bytes=total,entries=entries),indent=2))
print('Readback verified',total)
