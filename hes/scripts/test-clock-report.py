"""Replay FF across 32-bit wraps, stalled UI, adjusted time and interrupted reads."""
import io
import json
import subprocess
import zlib
from contextlib import redirect_stdout
from pathlib import Path
from runpy import run_path
from unittest.mock import patch

import watch190

here = Path(__file__).parent
report = run_path(str(here/'clock-report.py'))['report']
summarize = run_path(str(here/'boot-events.py'))['summarize']


def packet(t, seq=15, hz=19_200_000, rate=1, step=0):
    raw = (1 << 33) + t*hz
    mach = (1 << 34) + int(t*24_000_000*rate)
    ms = int(t*1000*rate)
    words = [0xff000243, seq, 150+t, hz, raw >> 32, raw & 0xffffffff,
             mach >> 32, mach & 0xffffffff, (ms-1000) & 0xffffffff, (ms+step-2000) & 0xffffffff]
    wire = ('HES243-'+''.join(f'{w:08X}' for w in words)+'-').encode()
    return wire + b'%08X' % zlib.crc32(wire)


def row(t, **kwargs):
    frame = packet(t, seq=15+128*(t//6), **kwargs)
    return dict(entry=7, read_start_ns=t*10**9, read_end_ns=t*10**9+200_000_000,
                continuous=True, rc=0, invalid=[], ep0=[watch190.decode_d9(frame)])


a, b = row(0), row(60)
assert 'CLOCK SAMPLE clock_hz=19200000 raw_ticks=8589934592 mach_ticks=17179869184' in next(summarize([json.dumps(a)]))
assert 'host=59.800..60.200s raw=60.000s mach=60.000s calendar=60.000s mach_ticks/raw_s=24.0000MHz' in next(report([a,b]))
assert 'mach=48.000s calendar=48.000s mach_ticks/raw_s=19.2000MHz' in next(report([a,row(60,rate=0.8)]))
assert 'calendar-minus-mach=-61.000s' in list(report([a,row(60,step=-61000)]))[1]
assert 'calendar-minus-mach=+10.000s' in list(report([a,row(60,step=10000)]))[1]
assert 'unavailable' in next(report([{}, dict(a,rc=4), dict(b,continuous=False)]))
for bad in (dict(b,entry=9), dict(b,invalid=['crc']), row(12), row(60,hz=24_000_000),
            dict(b,read_end_ns=0), dict(b,ep0=a['ep0']), dict(b,ep0=[dict(b['ep0'][0],mach_ticks=False)])):
    assert all('insufficient' in part for part in report([a,bad]))
for split in (None, dict(devices=[]), dict(entry=8)):
    assert len(list(report([a,split,b])))==2
for data in (packet(0,hz=0), packet(0,seq=14), packet(0)[:-1]+b'Z'):
    try:
        watch190.decode_d9(data)
    except ValueError:
        continue
    raise AssertionError('corrupt FF accepted')

output = io.StringIO()
with patch.object(watch190.time,'monotonic_ns',side_effect=[100,250]), \
     patch.object(watch190.subprocess,'run',return_value=subprocess.CompletedProcess([],0,packet(0),b'')), \
     redirect_stdout(output):
    watch190.read_e6('mock',7,8,watch190.decode_d9)
batch = json.loads(output.getvalue())
assert batch['read_start_ns']==100 and batch['read_end_ns']==250 and not batch['continuous']
print('FF clock snapshots, rollover, slow time, calendar steps, USB boundaries and host read bounds OK')
