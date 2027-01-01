"""Check HES KBL VFS capabilities. No EFI launch, counter, slot or disk writes."""
import argparse
import fcntl
import json
import subprocess
import time
from fastboot_lab import ROOT, check, present
from precheck243 import read_only

def probe(serial,fb,adb_state,enable,shell):
    if not present(serial,fb):raise ValueError('target absent')
    check(serial,fb)
    if not adb_state():
        enable()
        deadline=time.monotonic()+12
        while not adb_state():
            if time.monotonic()>=deadline:raise ValueError('KBL ADB unavailable')
            time.sleep(.4)
    help_text=shell('help')
    if 'KBL native VFS' not in help_text:raise ValueError('unexpected ADB environment')
    for name,size in [('unixnu',256*2**30),('userdata',423497728*512),('efisp',68*2**20)]:
        if shell('stat /dev/block/by-name/'+name).strip()!=f'type=block size={size}':
            raise ValueError('unexpected partition '+name)
    return help_text

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--enable-kbladb',action='store_true')
    if not p.parse_args().enable_kbladb:return
    lab=ROOT/'private/fastboot-lab'
    serial=json.loads((lab/'loopback.log').read_text().splitlines()[0])['serial']
    def call(*args):
        return subprocess.check_output(args,timeout=10,stderr=subprocess.STDOUT,text=True)
    def state():
        lines=call('adb','devices').splitlines()
        return any(x.split()==[serial,'device'] for x in lines)
    def enable():
        response=call('fastboot','-s',serial,'oem','kbladb')
        if 'OKAY' not in response or 'FAILED' in response:raise ValueError('kbladb not acknowledged')
    def shell(cmd):return call('adb','-s',serial,'shell','-T',cmd)
    with (lab/'lock').open('r') as lock:
        fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        print(probe(serial,read_only,state,enable,shell))
        print('KBL block sizes verified')

if __name__=='__main__':
    try:main()
    except (OSError,ValueError,subprocess.SubprocessError) as exc:raise SystemExit(str(exc))
