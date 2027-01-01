from watch190 import locate, identify

target = dict(locationID=5, idVendor=6353, idProduct=53261,
              IORegistryEntryID=80, **{"USB Serial Number": "target"})
other = dict(locationID=2, idVendor=1, idProduct=2, IORegistryEntryID=3)
port = locate([target, other], "target")
assert port == 5
assert identify([other], port) == []
assert identify([target, other], port) == [(6353, 53261, 80)]
assert identify([dict(target, IORegistryEntryID=81)], port) != identify([target], port)
assert identify([dict(other, locationID=5)], port) == [(1, 2, 3)]
for rows in ([], [other], [target, target]):
    try:
        locate(rows, "target")
    except ValueError:
        continue
    raise AssertionError("ambiguous or absent target accepted")
print("USB port tracking passed")
from unittest.mock import patch
from watch190 import snapshot
with patch("watch190.subprocess.check_output", return_value=b""):
    assert snapshot()==[]
    assert identify(snapshot(),port)==[]
from watch190 import poll
with patch("watch190.subprocess.check_output",side_effect=[b"bad",b"<?xml version='1.0'?><plist>",b""]):
    assert poll() is None and poll() is None and poll()==[]
print("USB invalid samples distinguished from disconnect")

from watch190 import details
interface = dict(bInterfaceNumber=1, bInterfaceClass=255, bInterfaceSubClass=66,
                 bInterfaceProtocol=1)
device = dict(target, IORegistryEntryChildren=[dict(IORegistryEntryChildren=[interface])])
assert details([other, device], port) == [
    dict(entry=80, product=None, interfaces=[[1,255,66,1]])]
assert details([device], port) != details([target], port)
print("USB nested interface tracking passed")

from watch190 import devices
nested = dict(device, IOObjectClass="IOUSBHostDevice")
hub = dict(other, IOObjectClass="IOUSBHostDevice", IORegistryEntryChildren=[nested])
rows = list(devices([hub]))
assert locate(rows, "target") == port
assert details(rows, 2)[0]["interfaces"] == []
assert details(rows, port)[0]["interfaces"] == [[1,255,66,1]]

# E4 packs header validation and Data state in the same word.
import zlib,runpy,json
from pathlib import Path
from watch190 import decode_d9
raw=b'HES243-'+b''.join(b'%08X'%v for v in (0xe4000243,16,91,7,0x30004,12,5,0,2,38))+b'-'
raw+=b'%08X'%zlib.crc32(raw)
sample=decode_d9(raw)
assert sample['secondary_started']==7 and sample['store_check']==3 and sample['persist_state']==4
assert sample['write_pages']==12 and sample['syncs']==5 and sample['gpu_busy_pct']==38
summary=runpy.run_path(str(Path(__file__).with_name('boot-events.py')))['summarize']
def link(live):
    return list(summary([json.dumps(dict(seconds=0, devices=[], details=live))]))
for bad in (None, True, 0, -1, "SS", 10**12):
    incomplete=details([dict(target,UsbLinkSpeed=bad)],port)
    assert "link_bps" not in incomplete[0] and len(link(incomplete))==1
for rate in (12_000_000,480_000_000,5_000_000_000,10_000_000_000):
    for obj,state in ((target,'pending'),(device,'present')):
        sample_info=details([other,dict(obj,UsbLinkSpeed=rate,bcdUSB=0x320)],port)
        assert link(sample_info)[1]==f'0s USBHOST link_bps={rate} interfaces={state}'
assert len(link(None))==len(link([None]))==1
assert 'DESKTOP' in next(summary([json.dumps(dict(ep0=[sample]))]))
try: decode_d9(raw[:-1]+(b'0' if raw[-1:]!=b'0' else b'1'))
except ValueError: pass
else: raise AssertionError('bad CRC accepted')
print('E4 decode, summary and CRC OK')
def health(bank,*words,seq=None):
    if seq is None:seq=bank*128+118
    frame=(0xd3000243,seq,100,bank,*words)
    wire=b'HES243-'+b''.join(b'%08X'%v for v in frame)+b'-'
    return decode_d9(wire+b'%08X'%zlib.crc32(wire))
first=health(4,720,0x02000a,719,0x0a000a,719,0x030201)
stage=health(0,0,0,715,0x02050005,714,0x1f010001)
rows=list(summary([json.dumps(dict(ep0=[stage,first,first]))]))
records=[r for r in rows if 'MARK HEALTH' in r]
assert len(records)==5 and 'Safari stage=header errno=5' in records[0]
assert 'caller=xpcproxy errno=1' in records[1]
assert 'first WindowServer exit status=0 sig=10 ns=2' in records[2]
assert 'VM codes=1/2/3' in records[-1]
sessions=runpy.run_path(str(Path(__file__).with_name('app-pressure.py')))['sessions']
assert len(next(iter(sessions(rows).values())).health)==5
assert list(next(iter(sessions(rows).values())).desktop())==['D3 banks read=2/9 missing=1,2,3,5,6,7,8']
empty=[health(i,0,0,0,0,0,0) for i in range(9)]
complete=list(summary([json.dumps(dict(ep0=empty+empty))]))
assert sum('MARK D3 BANK' in r for r in complete)==9
assert list(next(iter(sessions(complete).values())).desktop())==['D3 banks read=9/9 missing=none']
assert not health(7,0,0,0,0,0,0)['health']
assert health(8,720,7,720,2048,0,0)['health']==[(24,720,7),(25,720,2048)]
assert health(0,0,0,0,0,0,0,seq=9*128+118)['health_bank']==0
for seq in (117,246,118):
    try:health(0,1,0xff050001,0,0,0,0,seq=seq)
    except ValueError:pass
    else:raise AssertionError('invalid D3 accepted')
print('D3 launch, first fault, delayed replay and deduplication OK')
from watch190 import ReadPressure,scan_delay,urgent_sample
def timing(t,ops,hz=1000):
    return dict(ufs_ticks=t,ufs_commands=ops,counter_hz=hz)
pressure=ReadPressure()
assert pressure.delay([timing(0,0)],0)==0
assert pressure.delay([timing(1950,400),dict(part=1)],2)==8
assert pressure.delay([timing(2050,420)],12)==0
assert pressure.delay([timing(100,3)],14)==0
assert pressure.delay([timing(2100,403,2000)],16)==0
for k in ('panic','storage_error','io_errors','nil_assert','abort6','exit_seen','mcq_error','storage_fault'):
    assert urgent_sample({k:1}) and not urgent_sample({k:0})
    assert scan_delay([dict(fcntl=97,syscall=92,pid1_calls=50,pages=11000),{k:1}])==0.05
    pressure=ReadPressure()
    pressure.delay([timing(0,0)],0)
    assert pressure.delay([timing(2000,500),{k:1}],2)==0 and pressure.prev is None
print('Opt-in host pressure backoff, errors, resets and idle recovery OK')
