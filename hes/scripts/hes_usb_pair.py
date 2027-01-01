"""Private file-transfer credential, independent of the boot-mode credential."""
from pathlib import Path
import os
from hes_fb_key import pairing, KEY as RESTART_KEY

KEY = RESTART_KEY.with_name('usb-transfer.key')

def header(path, *, create=False, source=KEY):
    if source == RESTART_KEY:
        raise ValueError('file transfer requires its own pairing')
    secret=pairing(create=create,path=source)
    if RESTART_KEY.exists() and secret==pairing(path=RESTART_KEY):
        raise ValueError('file transfer and restart pairings must be independent')
    data=('#define HES_USB_PAIR_BYTES {'+','.join(str(b) for b in secret)+'}\n').encode('ascii')
    fd=os.open(path,os.O_CREAT|os.O_EXCL|os.O_WRONLY|os.O_NOFOLLOW,0o600)
    with os.fdopen(fd,'wb') as f:f.write(data)

if __name__=='__main__':
    import sys
    if len(sys.argv)!=2:raise SystemExit('expected private build destination')
    try:header(Path(sys.argv[1]))
    except FileNotFoundError:raise SystemExit('请先构建已配对的平板镜像，缺少本机文件传输密钥。')
