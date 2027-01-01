from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
from runpy import run_path

sessions = run_path(str(Path(__file__).with_name('app-pressure.py')))['sessions']
lines = [
    '1 tick=1 #critical-1 MARK RAM4K n=65536 trim=1',
    '1 tick=2 #critical-2 MARK RAM4K n=256 trim=2',
    '1 tick=3 #critical-3 MARK WRITE ms=210 pid=33 ext=0 kind=d mib=64 Core',
    '1 tick=4 #critical-4 MARK WRITE ms=220 pid=33 ext=0 kind=d mib=128 Core',
    '1 tick=5 #critical-5 MARK WRITE ms=221 pid=33 ext=1 kind=d mib=64 Core',
    '1 tick=6 #critical-6 MARK VPS 8 free=1000',
    '1 tick=7 #priority-1 EXIT 33 Core status=0 sig=9 ns=1 code=f',
    '1 tick=8 #priority-2 EXIT 33 Core status=0 sig=9 ns=1 code=f',
    '1 tick=9 #priority-3 EXIT 34 Test status=0 sig=9 ns=2 code=9',
    '1 PANIC test',
    '2 tick=1 #critical-1 MARK VM4K ms=12 free=100',
    '2 tick=2 #priority-1 EXIT 33 Core status=0 sig=10 ns=2 code=a',
    '2 tick=3 #critical-2 MARK GUI exec ms=20 pid=44 System Settings',
]
a, b = sessions(lines).values()
assert a.max_data == 65536 and a.max_vps == 8 and a.last_vm is None
assert a.killed == {'33'} and not a.bus and a.panic
assert a.writers == {('33', 'Core', '0', 'd'): 128, ('33', 'Core', '1', 'd'): 64}
assert b.last_vm == 12 and b.max_data is None and not b.writers and not b.killed
assert b.gui == {'System Settings': 20} and b.bus == {'33': 'Core'} and not b.panic
print('USB separation, sparse counters, write classes and distinct PID exits passed')

records = [
    'MARK LAUNCH input=214266 ms=214469 ops=96 busy=3 warm=1',
    'MARK GUI exec ms=215678 pid=857 System Settings',
    'MARK GUI exec ms=225678 pid=899 Safari',
    'MARK GUI exec ms=447122 pid=1395 System Settings',
    'MARK EXECBOOST input=447047 exec=447122 ms=447123 warm=0',
    'MARK STAGE tries=256 accepted=200 pages=1300',
    'MARK STAGEUI tries=128 accepted=99 pages=2222',
    'MARK STAGEUI tries=256 accepted=257 pages=4112',
    'MARK STAGEUI tries=512 accepted=300 pages=800',
    'MARK STAGEUI tries=64 accepted=41 pages=771',
]
for text in records + records:
    a.add(text)
assert list(a.launch_intervals())==[
    ('System Settings',215678,1412,'LAUNCH'),
    ('System Settings',447122,75,'EXECBOOST')]
assert a.stages=={'STAGE':(256,200,1300),'STAGEUI':(128,99,2222)}
a.add('MARK STAGEPAIR tries=256 accepted=145 pages=8120')
a.add('MARK STAGEPAIR tries=512 accepted=145 pages=8121')
a.add('MARK STAGEPAIR tries=512 accepted=513 pages=28728')
assert a.stages['STAGEPAIR']==(256,145,8120)
b.add('MARK GUI exec ms=215678 pid=857 System Settings')
assert not list(b.launch_intervals()) and not b.stages
print('Launch proximity, delayed votes, separate admission samples and malformed counters OK')

for line in ('EXIT 101 SafariLaunchAgen status=0 sig=9 ns=3 code=4',
             'EXIT 101 SafariLaunchAgen status=0 sig=9 ns=3 code=4',
             'EXIT 102 SafariLaunchAgen status=0 sig=9 ns=3 code=4',
             'EXIT 103 SafariLaunchAgen status=0 sig=9 ns=3 code=2',
             'EXIT 104 SafariLaunchAgen status=0 sig=9 ns=2 code=4'):
    a.add(line)
assert a.constraint_exits == {('101','SafariLaunchAgen'), ('102','SafariLaunchAgen')}
for event in ('1 0 1 4dc 0 b 2 b','5 4 1 2c 1 0 0 0','6 1 2 88 0 9 3 4',
              '1 0 3 0 0 0 0 0','1 0 2 4dc 100 b 2 b','2 0 1 3 0 80 0 0','4 ff 1 3 0 b 2 b',
              '5 0 1 1 0 b 2 b secret','6 1 2 88 0 9 3'):
    a.add('MARK SERVICE '+event)
assert a.service_exits=={(1,'Safari',1244):(1,0,11,2,11),(5,'bluetoothd',44):(1,1,0,0,0),
                         (6,'com.apple.WebKit.WebContent',136):(2,0,9,3,4)}
assert not b.constraint_exits
for row in ('EXIT 2684 com.apple.WebKit status=0 sig=6 ns=13 code=3',
            'MARK SERVICE 6 1 2 a7c 0 6 d 3',
            'EXIT 2740 com.apple.WebKit status=0 sig=6 ns=13 code=3',
            'EXIT 2742 com.apple.WebKit status=0 sig=6 ns=13 code=4',
            'EXIT 2743 Other status=0 sig=6 ns=13 code=3'):
    a.add(row)
assert a.webkit_metal=={2684,2740} and not b.webkit_metal
assert a.vote_samples == {(214266,None): {(214469,1)}, (447047,447122): {(447123,0)}}
print('Warm votes and deduplicated launch constraint exits stay isolated by USB')

r = sessions([
    '3 tick=2 #critical-1 MARK RAMWIN page=4096 span=3294720 actual=3293696 managed=3293696',
    '3 tick=3 #critical-2 MARK RAMWIN page=4096 span=3294720 actual=3293696 managed=3293696',
    '3 tick=4 #critical-3 MARK RAMWIN page=4096 span=12 actual=160 managed=120',
    '3 tick=5 #critical-4 MARK VM4K ms=123 free=904 goal=16000 avail=200000 wire=111111 comp=250000',
    '3 tick=6 #critical-5 MARK VPS 8 free=904 a=1 i=2 ext=128/128',
    '3 tick=7 #critical-6 MARK VM4K ms=155 free=980 goal=16000 avail=200000 wire=111111 comp=250000',
    '3 tick=8 #critical-7 MARK WSFAULT pid=109 code=a sig=10',
    '4 tick=1 #critical-1 MARK RAMWIN page=4096 span=3294720 actual=0 managed=0',
])
assert r['3'].windows == {(3294720,3293696,3293696)} and not r['4'].windows
assert r['3'].low_free == (904,123,16000,200000,111111,250000)
assert (r['3'].first_vps_after_ms, r['3'].first_ws_fault_after_ms, r['3'].last_vps_queue) == (123,155,(128,128))
assert r['4'].low_free is None and r['4'].last_vps_queue is None
print('RAM capacity, free page minimum and sparse VPS/WS observations OK')
assert r['3'].ws_faults=={'109':('a',())}

def report_text(sample):
    out=StringIO()
    with redirect_stdout(out):
        sample.report()
    return out.getvalue()

assert '904 pages (3.53 MiB)' in report_text(r['3'])
wide=sessions([
    '1 tick=1 #critical-1 MARK VM4K ms=10 free=256 goal=10 avail=400 wire=30 comp=1',
    '1 tick=2 #critical-2 MARK RAM4K n=256 trim=1',
    '1 tick=3 #critical-3 MARK RAMWIN page=16384 span=823680 actual=823424 managed=823424',
    '2 tick=1 #critical-1 MARK VM4K ms=10 free=256 goal=10 avail=400 wire=30 comp=1',
    '2 tick=2 #critical-2 MARK RAMWIN page=16384 span=3294720 actual=3293696 managed=3293696',
    '3 tick=1 #critical-1 MARK RAMWIN page=16384 span=800000 actual=800000 managed=800000',
    '3 tick=2 #critical-2 MARK RAMWIN page=4096 span=800000 actual=800000 managed=800000',
])
summary=report_text(wide['1'])
assert '256 pages (4.00 MiB)' in summary and 'Data 1.0 MiB' in summary
assert '12870.00/12866.00/12866.00 page=16384' in summary
assert '256 pages at 10 ms' in report_text(wide['2'])
assert 'inconsistent readbacks' in report_text(wide['3'])

ws=sessions([
    '1 tick=2 #critical-2 MARK VM4K ms=476000 free=100',
    '1 tick=3 #critical-3 MARK WSFAULT pid=113 code=a sig=10 vm=23/37/0',
    '1 tick=4 #critical-4 MARK WSFAULT pid=114 code=a sig=10 vm=0/0/0',
    '1 tick=5 #critical-5 MARK WSFAULT pid=115 code=a sig=10 vm=999/0/0',
    '1 tick=6 #critical-6 MARK WSFAULT pid=116 code=a sig=10 vm=23/37',
])['1']
assert ws.first_ws_fault_after_ms==476000
assert ws.ws_faults=={'113':('a',(23,37,0)),'114':('a',(0,0,0))}
print('WindowServer recent VM events, old logs and truncated records OK')

app=sessions([
    '1 MARK SERVICE bb8 3 2 78a 0 b 2 b',
    '1 MARK VM4K ms=3001 free=8 goal=16000 avail=900000 wire=980000 comp=141',
    '1 MARK VM4K ms=999 free=12 goal=16000 avail=900000 wire=980000 comp=142',
    '1 MARK VM4K ms=1000 free=897 goal=16000 avail=910000 wire=980000 comp=143',
    '1 MARK APPFAULT bb0 78a 1 b 1 2517 381 380',
    '1 MARK APPFAULT bb1 78a 1 b 2 2517 381 380',
    '1 MARK GUI gpu ms=2800 pid=1930 n=1',
    '1 MARK GUI exec ms=2200 pid=1930 com.apple.WebKit.GPU',
    '2 MARK VM4K ms=2999 free=4 goal=16000 avail=910000 wire=980000 comp=144',
])['1']
assert app.before_exit(3000) == (897,1000,16000,143)
assert app.before_exit(5002) is None
assert app.app_faults == {(2992,1930,11):(1,1,0x2517,897,896)}
assert app.gui_pids[1930] == (2200,'com.apple.WebKit.GPU') and app.gpu_first[1930] == 2800

samples=sessions([
    '1 tick=91 WS BSD 5503 7 2274321 478 6 6 0',
    '1 tick=92 DPU COUNTS sync_calls=0 sync_edges=0 sync_software=0 dpu_programs=32106 dpu_latches=32106 dpu_boot_returns=0 dpu_lost=0',
    '1 tick=93 #critical-33 MARK GPU CLIENT refused=128 children=4',
    '1 tick=94 #critical-34 MARK GPU CLIENT refused=64 children=5',
    '1 tick=95 MARK HEALTH 25 115 00000000 GPU unsupported probes16=0',
    '1 tick=96 MARK HEALTH 24 111 00000003 GPU children=3',
    '1 tick=97 MARK HEALTH 24 111 00000003 GPU children=3',
    '1 tick=98 MARK HEALTH 24 111 0100000a invalid image',
    '1 tick=99 MARK HEALTH 26 117 00040004 GPU failed open phase=4 children=4',
    '1 tick=100 WS BSD 5571 9 2295975 478 8 6 0',
    '1 tick=101 DPU COUNTS sync_calls=0 sync_edges=0 sync_software=0 dpu_programs=32106 dpu_latches=32106 dpu_boot_returns=0 dpu_lost=0',
    '1 tick=102 WS BSD 9 9 4294967296 0 8 6 0',
    '2 tick=103 WS BSD 111 1 200 99 0 0 0',
    '1 tick=104 MARK GPU CLIENT refused=4294967296 children=4',
])
assert list(samples['1'].desktop())==[
    'WindowServer pid=5503->5571 pid_changes=7->9 exits=6->8 samples=2',
    'Display programs=32106->32106 latches=32106->32106 lost=0->0 samples=2',
    'GPU probes refused=64->128 children=5->4 peak=5 samples=2',
    'GPU D3 children=3->3 ms=111..111 peak=3 samples=1',
    'GPU D3 unsupported probes16=0->0 ms=115..115 peak=0 samples=1',
]
assert len(samples['1'].health)==3 and len(samples['2'].ws_samples)==1

mapped, legacy = sessions([
    '1 tick=1 #critical-1 MARK DATAMAP physmap=1 ptrMiB=3462 dataMiB=3462 sharedMiB=3462',
    '1 tick=2 #critical-2 MARK RAM4K n=676226 trim=1',
    '1 tick=3 #critical-3 MARK KVA NOSPACE n=2 range=1 KiB=44 flags=11c00181',
    '1 tick=4 #critical-4 MARK KVA NOSPACE n=3 range=1 KiB=44 flags=11c00181',
    '2 tick=1 #critical-1 MARK DATAMAP physmap=1 ptrMiB=0 dataMiB=0 sharedMiB=0',
    '2 tick=2 #critical-2 MARK KVA NOSPACE n=1 range=1 KiB=4 flags=',
]).values()
assert mapped.map_sizes == {(3462,3462,3462)} and not legacy.map_sizes
assert mapped.no_space == {2:(1,44,0x11c00181)} and not legacy.no_space
