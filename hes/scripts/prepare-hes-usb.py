"""Private disposable guest only. Never load jobs on the build Mac."""
from pathlib import Path
import hashlib, os, plistlib, re, runpy, subprocess, tempfile
h=runpy.run_path(str(Path(__file__).with_name('prepare-od16.py')))
src=h['out'].with_name('data-hes-quiet.dbr')
dst=src.with_name('data-hes-usb.dbr')
key=src.with_name('hes-usb-host')
pub=Path.home()/'.ssh/id_ed25519_unixnu.pub'
def payload():
    user=pub.read_text().split()
    assert user[0]=='ssh-ed25519' and re.fullmatch('[A-Za-z0-9+/=]+',user[1])
    subprocess.run(['ssh-keygen','-l','-f',pub],check=True,stdout=subprocess.DEVNULL)
    config=b'''Port 2222
ListenAddress 127.0.0.1
HostKey /private/etc/ssh/hes-usb-host
AuthorizedKeysFile /private/etc/ssh/hes-usb-authorized
AllowUsers hes
PermitRootLogin no
PubkeyAuthentication yes
AuthenticationMethods publickey
PasswordAuthentication no
KbdInteractiveAuthentication no
UsePAM yes
DisableForwarding yes
LoginGraceTime 90
MaxSessions 2
PidFile /private/var/run/hes-usb-sshd.pid
Subsystem sftp internal-sftp
'''
    ssh=dict(Label='local.hes.usb-sshd',RunAtLoad=True,KeepAlive=True,ThrottleInterval=20,
        ProgramArguments=['/usr/sbin/sshd','-D','-e','-f','/private/etc/ssh/hes-usb.conf'],
        StandardErrorPath='/private/var/log/hes-usb-sshd.log')
    return {'private/etc/ssh/hes-usb-host':(key.read_bytes(),0o600),
        'private/etc/ssh/hes-usb-authorized':((' '.join(user[:2])+'\n').encode(),0o644),
        'private/etc/ssh/hes-usb.conf':(config,0o644),
        'Library/LaunchDaemons/local.hes.usb-sshd.plist':(plistlib.dumps(ssh),0o644)}
def verify(m):
    for name,(data,mode) in payload().items():
        f=m/name
        assert f.resolve()==f and f.read_bytes()==data,name
        assert f.stat().st_mode&0o777==mode,name
if __name__=='__main__':
    if not key.exists():
        subprocess.run(['ssh-keygen','-q','-t','ed25519','-N','','-C','hes-usb','-f',key],check=True)
    assert not key.stat().st_mode&0o077
    host=subprocess.check_output(['ssh-keygen','-y','-f',key]).split()[:2]
    assert host==key.with_suffix('.pub').read_bytes().split()[:2]
    key.with_name('hes-usb-known-hosts').write_bytes(b'hes-usb '+b' '.join(host)+b'\n')
    assert hashlib.sha256(src.read_bytes()).hexdigest()==src.with_suffix('.sha256').read_text().strip()
    with tempfile.TemporaryDirectory(dir=src.parent) as t:
        raw=Path(t)/'guest.raw'
        h['expand'](src,raw)
        opts=['-imagekey','diskimage-class=CRawDiskImage','-owners']
        ids={}
        with h['mount'](raw,opts+['off']) as m:
            for name,(data,mode) in payload().items():
                f=m/name
                assert f.resolve()==f and f.parent.is_dir()
                with f.open('xb') as stream:stream.write(data)
                f.chmod(mode)
                ids[f.stat().st_ino]=(f.name,f.parent.stat().st_ino,f.stat().st_mode)
            verify(m)
        h['owners'](raw,ids)
        with h['mount'](raw,opts+['on','-readonly']) as m:
            for name,(_,mode) in payload().items():
                st=(m/name).stat()
                assert st.st_uid==0 and st.st_mode&0o777==mode
        out=Path(t)/'usb.dbr'
        h['d'].pack(raw,out)
        os.replace(out,dst)
        dst.with_suffix('.sha256').write_text(hashlib.sha256(dst.read_bytes()).hexdigest()+'\n')
