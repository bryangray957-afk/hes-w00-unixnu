"""Run both jobs locally with shortened deadlines and an isolated temp directory."""
from pathlib import Path
import os, subprocess, tempfile
def script(role):
    return Path(f'hes/scripts/d100-{role}.sh').read_text()
with tempfile.TemporaryDirectory() as tmp:
    server=script('control').replace('/private/tmp',tmp).replace('/bin/sleep 1','/bin/sleep 0.03')
    client=script('input').replace('/private/tmp',tmp).replace('msg=$(/sbin/mount_tmpfs','msg=$(true').replace('parent == 1 ',f'parent == {os.getpid()} ').replace('target=40','target=1').replace('target=90','target=2').replace('/bin/sleep 5','/bin/sleep 0.1')
    with subprocess.Popen(['/bin/bash','-c',server]) as proc:
        out=subprocess.check_output(['/bin/bash','-c',client],timeout=12,text=True)
        assert proc.wait(timeout=4)==0 and 'OK 3 PID' in out
        print(out.splitlines()[-2:])
