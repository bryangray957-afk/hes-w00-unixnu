"""Carry only this HES-W00's own controller address into its private image.
No bonds, link keys, scan results, or other devices are imported.
"""
import os,re,stat,struct,subprocess,sys
from pathlib import Path

def valid(address):
    return (len(address)==6 and not address[0]&1 and address[:3] not in
            (bytes(3),b'\x02\0\0',bytes([255])*3))

def capture(work,serial):
    def read(command):
        return subprocess.check_output(['adb','-s',serial,'shell',command],text=True).strip()
    if (read('getprop ro.product.model')!='HES-W00' or
        read('getprop ro.build.version.incremental')!='11DLDLD117C00E100'):
        raise ValueError('Expected HES-W00 .117 in stock Android')
    answer=read('settings get secure bluetooth_address')
    if not re.fullmatch(r'(?:[0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}',answer):
        raise ValueError('Stock Bluetooth identity unavailable')
    address=bytes.fromhex(answer.replace(':',''))
    # Validate against the local controller line only. Android redacts the prefix.
    suffix=read("dumpsys bluetooth_manager | sed -n '1,15p' | grep -i 'Address:' | head -1 | tail -c 6")
    if not valid(address) or not answer.upper().endswith(suffix.upper()) or len(suffix)!=5:
        raise ValueError('Local Bluetooth identity mismatch')
    with (work/'controller.bin').open('xb') as out:out.write(address)
    print('Verified local HES-W00 Bluetooth controller identity')

def address_offset(b):
    # Hamilton TLV type 2. Work on a private in-memory copy of the .117
    # board file. Only tag 2 is individualized. Never modify stock input.
    if len(b)!=10140 or b[0]!=2 or int.from_bytes(b[1:4],'little')!=len(b)-4:
        raise ValueError('Wrong Hamilton NVM')
    i=4
    tags={}
    while i<len(b):
        if i+12>len(b):raise ValueError('Truncated Hamilton tag')
        tid,size=struct.unpack_from('<HH',b,i)
        i+=12
        if i+size>len(b):raise ValueError('Truncated Hamilton tag payload')
        if tid in (2,17,27):
            if tid in tags:raise ValueError('Duplicate Hamilton tag')
            tags[tid]=(i,size)
        i+=size
    if {t:v[1] for t,v in tags.items()}!={2:6,17:6,27:12}:
        raise ValueError('Unexpected Hamilton UART NVM')
    return tags[2][0]

def nvm(work,b):
    start=address_offset(b)
    f=work/'controller.bin'
    if os.getenv('HES_BT_PERSONAL')!='1':
        if os.path.lexists(f):raise ValueError('Refusing private BT identity in generic build')
        return b
    st=f.lstat()
    if not stat.S_ISREG(st.st_mode) or st.st_uid!=os.getuid() or st.st_nlink!=1 or st.st_mode&0o077 or st.st_size!=6:
        raise ValueError('Invalid local controller file')
    address=f.read_bytes()
    if not valid(address):raise ValueError('Invalid Bluetooth controller address')
    return b[:start]+address[::-1]+b[start+6:]

if __name__=='__main__':
    os.umask(0o077)
    place=Path(os.environ['HES_DAILY_WORK']).resolve(strict=True)
    if (len(sys.argv)!=2 or os.environ.get('HES_BT_PERSONAL')!='1' or
        place.stat().st_uid!=os.getuid() or place.stat().st_mode&0o077):
        raise SystemExit('Expected private work directory and a single stock device serial')
    capture(place,sys.argv[1])
