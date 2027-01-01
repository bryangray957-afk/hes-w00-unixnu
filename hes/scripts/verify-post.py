"""Check the standalone corecrypto POST input in the actual FAT payload."""
from pathlib import Path
import hashlib,hmac,struct,subprocess,sys
def verify(data):
    if struct.unpack_from('<I',data)[0]!=0xfeedfacf: raise ValueError('not Mach-O 64')
    p=32
    code=mac=None
    for _ in range(struct.unpack_from('<I',data,16)[0]):
        cmd,size=struct.unpack_from('<II',data,p)
        if cmd==25:
            for j in range(struct.unpack_from('<I',data,p+64)[0]):
                name,seg,va,n,off=struct.unpack_from('<16s16sQQI',data,p+72+80*j)
                if name.rstrip(b'\0')==b'__text' and seg.rstrip(b'\0') in (b'__TEXT',b'__TEXT_EXEC') and code is None:
                    code=off,n
                if name.rstrip(b'\0')==b'__fips_hmacs':
                    if n!=32 or mac is not None: raise ValueError('unexpected HMAC layout')
                    mac=data[off:off+n]
        p+=size
    if not code or not mac: raise ValueError('POST sections not found')
    start,length=code
    def valid(b):return hmac.compare_digest(mac,hmac.digest(bytes(1),b,'sha256'))
    text=bytearray(data[start:start+length])
    if len(text)!=length or not valid(text):raise ValueError('corecrypto POST HMAC mismatch')
    text[length//2]^=1
    if valid(text):raise ValueError('damaged text accepted')
    print('POST HMAC verified, one-bit corruption rejected, kernel SHA256',hashlib.sha256(data).hexdigest())
if __name__=='__main__':
    p=Path(sys.argv[1])
    kernel=subprocess.check_output(['mtype','-i',str(p)+'@@3153920','::EFI/UniXNU/Payloads/kernel.macho']) if p.suffix=='.img' else p.read_bytes()
    verify(kernel)
