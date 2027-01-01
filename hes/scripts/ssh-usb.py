"""Connect to the HES guest on the same pinned physical port as a Fastboot capture."""
import sys,os,shlex,json
from pathlib import Path
from watch190 import snapshot,identify,details
if len(sys.argv)<2:sys.exit('usage: ssh-usb.py CAPTURE/raw.jsonl [command ...]')
with open(sys.argv[1]) as f: first=json.loads(next(f))
port=first['location']
if type(port)!=int or not 0<port<=0xffffffff or len(first['devices'])!=1 or first['devices'][0][:2]!=[6353,53261]:
    sys.exit('Expected Fastboot capture')
rows=snapshot()
devices=identify(rows,port)
if len(devices)!=1 or devices[0][:2]!=(0x1209,1) or details(rows,port)[0]['interfaces']!=[[0,255,0,0]]:
    sys.exit('HES USB interface unavailable')
base=Path(__file__).resolve().parents[2]/'private/hes16'
proxy=shlex.join([str(base/'hes-usb-proxy'),str(int(devices[0][2])),str(port)])
args=['ssh','-F','/dev/null','-o','ProxyCommand='+proxy,'-o','HostKeyAlias=hes-usb',
      '-o','StrictHostKeyChecking=yes','-o','UserKnownHostsFile='+str(base/'hes-usb-known-hosts'),
      '-o','GlobalKnownHostsFile=/dev/null','-o','BatchMode=yes','-o','IdentitiesOnly=yes',
      '-o','ConnectTimeout=55','-o','ServerAliveInterval=15','-o','ServerAliveCountMax=2',
      '-i',str(Path.home()/'.ssh/id_ed25519_unixnu'),'hes@hes-usb',*sys.argv[2:]]
os.execv('/usr/bin/ssh',args)
