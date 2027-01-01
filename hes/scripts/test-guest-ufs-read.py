"""Check the guest-only read test without reading the host's system files."""
from pathlib import Path
from tempfile import TemporaryDirectory
import re
import subprocess

from hes_large_seed import settings, FB, METER, AGENT

src = Path(__file__).with_name('guest-ufs-read.command').read_text()
opts = dict(native=True, chinese=True, recovery=True, tablet=True)
plain = settings({'tilesize':64}, **opts)
meter = settings({'tilesize':64}, **opts, meter=True)
assert METER not in plain and meter.pop(METER) == src.encode()
assert meter == plain and AGENT not in meter and FB in meter
files = re.findall(r"^    '(/System/[^']+)'$", src, re.M)
assert len(set(files)) == len(files) == 12
assert all('..' not in f and f.endswith(('.bin','.car','.weights','.dat')) for f in files)
assert src.count('of=/dev/null') == src.count('/bin/dd ') == 1
assert '/dev/disk' not in src and 'sudo' not in src and 'purge' not in src
subprocess.run(['/bin/zsh','-fn',str(Path(__file__).with_name('guest-ufs-read.command'))],check=True)
with TemporaryDirectory() as tmp:
    root=Path(tmp)
    dialog=src.split("<<'OSA'\n")[1].split('\nOSA')[0]
    subprocess.run(['/usr/bin/osacompile','-o',str(root/'dialog.scpt'),'-'],check=True,input=dialog,text=True)
    # Stub the registry only. Exercise real BSD dd, parallel children and
    # waits with a sparse local file. No payload file is read from the host OS.
    dummy=root/'fixture'
    with dummy.open('xb') as stream:
        stream.truncate(64*1048576)
    mock=root/'mock'
    mock.write_text('''#!/bin/sh
count=0
if [ -f "$HOME/n" ]; then read -r count <"$HOME/n"; fi
count=$((count+1))
echo "$count" >"$HOME/n"
p=$((count*16384))
t=$((count*19200000))
hz=19200000
err=0
case "$CASE" in
    empty) exit 0;;
    bad) err=1;;
    clock) if [ "$count" = 3 ]; then hz=24000000; fi;;
    reset) if [ "$count" = 3 ]; then p=0; fi;;
    frozen) t=12;;
    cache) p=256;;
    extra) p=$((count*50000));;
    huge) p=4294967296;;
esac
echo "  \\"HESReadMeter\\" = \\"MARK UFSMETER t=$t hz=$hz p=$p d=$p err=$err\\""
''')
    mock.chmod(0o700)
    script=src.split('/usr/bin/osascript')[0]
    script=script.replace('[[ $HOME == /Users/hes && $EUID == 501 ]]','true').replace('/usr/sbin/ioreg','"$HOME/mock"')
    for f in files:
        script=script.replace(f,str(dummy))
    assert '/System/' not in script and '/usr/sbin/ioreg' not in script
    def run(mode, code=script, good=True):
        (root/'n').unlink(missing_ok=True)
        result=subprocess.run(['/bin/zsh','-fc',code],env={'HOME':tmp,'CASE':mode},
                              capture_output=True,text=True,timeout=25)
        assert result.returncode == (0 if good else 1),(mode,result.stdout,result.stderr)
        return result.stdout
    for mode in ('empty','bad','clock','reset','frozen','huge'):
        assert 'MB/s' not in run(mode,good=False)
    ok=run('ok')
    assert ok.count('UFS 67 MB/s')==6 and '7 路重读' in ok and '1 路首读' in ok
    assert '可能命中缓存' in run('cache')
    assert '含额外读取' in run('extra',script.replace('zmodload zsh/datetime','false'))
    with dummy.open('wb') as stream:
        stream.truncate(1)
    assert 'MB/s' not in run('short',good=False)
    dummy.unlink()
    assert '跳过' in run('missing',good=False)
print('Read-only test: guest payload, parallel BSD reads, clock, cache, extra I/O, short reads, failures and missing files OK')
