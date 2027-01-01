"""Private HES WPA2-Personal profiles. No passphrase in the build tree."""
import os, sys, stat, getpass, hashlib, warnings
from pathlib import Path

def profile(name, secret):
    ssid=name.encode('utf-8')
    phrase=secret.encode('utf-8')
    if not 1<=len(ssid)<=32 or any(c in ssid for c in (0,10,13)):
        raise ValueError('网络名须为 1 至 32 字节')
    if not 8<=len(phrase)<=63 or any(c in phrase for c in (0,10,13)):
        raise ValueError('WPA2 个人密码须为 8 至 63 字节')
    # Standard WPA2 PSK mode supported by nw_supplicant_frontend.c. The PMK
    # is itself sufficient to connect. Treat the entire boot image as secret.
    key=hashlib.pbkdf2_hmac('sha1',phrase,ssid,4096,32)
    return b'HES1'+bytes([len(ssid)])+ssid.ljust(32,b'\0')+key.hex().encode('ascii')

def valid(b):
    return (len(b)==101 and b.startswith(b'HES1') and 1<=b[4]<=32 and
            all(c not in b[5:5+b[4]] for c in (0,10,13)) and
            not any(b[5+b[4]:37]) and all(c in b'0123456789abcdef' for c in b[37:]))

def saved():
    """The local secondary HES1 record is never used in a generic image."""
    if os.getenv('HES_WIFI_PERSONAL')!='1':return b''
    private=Path(__file__).resolve().parents[2]/'private'
    path=private/'hes-autojoin.bin'
    if not os.path.lexists(path):return b''
    st=private.lstat()
    if not stat.S_ISDIR(st.st_mode) or st.st_uid!=os.getuid() or st.st_mode&0o077:
        raise RuntimeError('私人网络配置目录不安全')
    fd=os.open(path,os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK)
    with os.fdopen(fd,'rb') as f:
        st=os.fstat(f.fileno())
        if (not stat.S_ISREG(st.st_mode) or st.st_uid!=os.getuid() or st.st_nlink!=1 or
            st.st_size!=101 or st.st_mode&0o077):
            raise RuntimeError('附加网络配置权限或格式不符')
        data=f.read(102)
    if not valid(data):raise RuntimeError('附加网络配置无效')
    return data

def read_private(work):
    f=work/'personal.bin'
    if os.getenv('HES_WIFI_PERSONAL')!='1':
        if os.path.lexists(f):raise RuntimeError('拒绝将私人网络配置混入通用版')
        return None
    st=f.lstat()
    if (not stat.S_ISREG(st.st_mode) or st.st_uid!=os.getuid() or
        st.st_nlink!=1 or st.st_mode&0o077 or st.st_size!=101):
        raise RuntimeError('私人网络配置权限或格式不符')
    data=f.read_bytes()
    if not valid(data):raise RuntimeError('私人网络配置无效')
    return data

def main():
    work=Path(os.environ['HES_DAILY_WORK']).resolve(strict=True)
    if (len(sys.argv)!=1 or not sys.stdin.isatty() or os.getenv('HES_WIFI_PERSONAL')!='1'
            or work.stat().st_uid!=os.getuid() or work.stat().st_mode&0o077):
        raise SystemExit('仅支持在本机私有构建目录通过终端输入')
    warnings.simplefilter('error',getpass.GetPassWarning)
    os.umask(0o077)
    print('个人版会包含可用于联网的密钥，请勿分享镜像。')
    name=getpass.getpass('Wi-Fi 名称（隐藏输入）  ')
    secret=getpass.getpass('WPA2 密码（隐藏输入）  ')
    try:data=profile(name,secret)
    except ValueError as exc:raise SystemExit(str(exc))
    finally:del name,secret
    if not valid(data):raise SystemExit('网络配置无效')
    with (work/'personal.bin').open('xb') as out:out.write(data)
    if read_private(work)!=data:raise SystemExit('网络配置校验失败')
    print('已生成单个私人网络配置，未保存明文密码。')

if __name__=='__main__':main()
