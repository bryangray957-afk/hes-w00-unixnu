"""Small in-memory EP0 captures for the desktop watchdog report."""
import io
import json
from pathlib import Path
from runpy import run_path
from unittest.mock import patch

api = run_path(str(Path(__file__).with_name('desktop-watchdog.py')))


def capture(rows):
    data = ''.join(json.dumps(row) + '\n' for row in rows)
    with patch.object(Path, 'open', return_value=io.StringIO(data)):
        return api['read'](Path('.'))


def batch(t, seq, entry=1, active=True):
    packets = [dict(seq=seq+i, tick=seq+i) for i in range(128)]
    packets[0].update(dict.fromkeys(api['PATH'], 75))
    if active:
        packets[1].update(ws_pid=99, ws_pid_changes=1, ws_bsd_returns=100+t,
                          ws_exits=0, ws_last_bsd=478, watchdog_3e9=t, watchdog_other=2)
    packets[2].update(dropped=t, gpu_submissions=t)
    return dict(entry=entry, unix_ns=t*10**9, ep0=packets)


def show(rows, limit=100):
    return '\n'.join(api['report'](rows, limit))


a, b, c = batch(0, 12), batch(10, 140), batch(15, 268)
msg = b'EXIT 123 Widget status=0 sig=9 ns=20 code=3e9'.ljust(96, b'\0')
for i in range(4):
    a['ep0'][4+i].update(event=33, part=i, chunk=msg[i*24:i*24+24].hex())
data = capture([a, b, c, batch(0, 12, 2, False)])
out = show(data[1], 10)
assert 'observed=1' in out and 'drops peak=10' in out
assert '0.0-10.0s tick=12-140 WS PATH' in out
assert '99/1/100/0 -> 99/1/110/0' in out and '0x3e9=10 other=2' in out
assert 'FD unavailable' in show(data[2]) and 'observed=0' in show(data[2])
assert capture([dict(entry=1, unix_ns=0, ep0=[])]) == {}
for bad in (batch(10, 141), batch(21, 140), dict(b, rc=4), dict(b, continuous=False)):
    assert 'WS PATH' not in show(capture([a, bad])[1])
for value in (76, 1 << 32, -1, True):
    bad = batch(10, 140)
    bad['ep0'][0]['ws_leave'] = value
    assert 'WS PATH' not in show(capture([a, bad])[1])
bad = batch(10, 140)
bad['ep0'][1]['ws_bsd_returns'] = 50
assert 'counter decreased' in show(capture([a, bad])[1])
bad['ep0'][1]['ws_pid'] = 101
assert 'PID changed' in show(capture([a, bad])[1])
for field,value in (('ws_pid_changes',3),('ws_exits',1)):
    reused=batch(10,140)
    reused['ep0'][1][field]=value
    text=show(capture([a,reused])[1])
    assert 'WS identity unconfirmed or changed' in text and '99/1/100/0 ->' not in text
    assert '0/2 -> 10/2' in text  # System watchdogs do not depend on the last PID.
missing=batch(10,140,active=False)
text=show(capture([a,missing,c])[1])
assert 'incomplete F9/FD pairs' in text and '99/1/100/0 ->' not in text
unpaired=batch(10,140)
for key in list(unpaired['ep0'][1]):
    if key not in ('seq','tick'):
        unpaired['ep0'][2][key]=unpaired['ep0'][1].pop(key)
assert 'incomplete F9/FD pairs' in show(capture([a,unpaired,c])[1])
for i,part in enumerate((a,b,c)):
    part['ep0'][24].update(contact_frames=i+2,hid_down=i,hid_up=0,hid_errors=0)
assert 'FB contact frames/HID down/up/errors 2/0/0/0 -> 3/1/0/0' in show(capture([a,b,c])[1])
def timeline(*batches):
    records = capture(batches)[1]
    return '\n'.join(api['timeline'](records, 1_700_000_000_000_000_000))

def hid_batch(i, **changes):
    row=batch(i*5,12+128*i)
    row['ep0'][27].update(dict.fromkeys(api['TOUCH_STABILITY'],i+1))
    row['ep0'][29].update(dict.fromkeys(api['TOUCH_QUIET'],i+3))
    sample=row['ep0'][31]
    sample.update(hid_status=0x109,hid_sample=1+i,hid_attempts=13+i*7,hid_drops=2+i,
                  hid_head=1024-i*1024,hid_tail=1024-i*128,hid_notifications=10+i)
    sample.update(changes)
    return row

queue_text=timeline(hid_batch(0),hid_batch(1))
assert 'D7 state=ready generation=1 empty=1' in queue_text
assert 'accepted=6 head_changed=1 tail_changed=1' in queue_text
assert 'delta_stable_churn=1' in queue_text
assert ' D5 quiet_training=3' in queue_text and 'delta_quiet_cleared=1' in queue_text
reset=hid_batch(1)
reset['ep0'][29]['quiet_evaluated']=0
assert 'delta_quiet_cleared' not in timeline(hid_batch(0),reset)
assert 'delta_quiet_cleared' not in timeline(hid_batch(0),dict(hid_batch(1),continuous=False))
for broken in (dict(hid_sample=1),dict(hid_status=0x209),dict(hid_status=0x103),
               dict(hid_attempts=12),dict(hid_drops=11),dict(hid_notifications=1),dict(hid_head=-1)):
    assert 'delta_hid_attempts' not in timeline(hid_batch(0),hid_batch(1,**broken))
assert 'delta_hid_attempts' not in timeline(hid_batch(0),dict(hid_batch(1),continuous=False))
def stall(second):
    return show(capture([hid_batch(0),second,hid_batch(2, hid_head=2)])[1])

assert 'accepted=6 notifications=1 head_changes_observed=1 nonempty_samples=1/2' in stall(hid_batch(1))
assert 'generations=2 comparison skipped' in stall(hid_batch(1,hid_status=0x209))
assert 'inconsistent D7' in stall(hid_batch(1,hid_sample=1))
assert 'incomplete D7' in stall(batch(5,140))
assert 'HID queue during' not in stall(dict(hid_batch(1),rc=5))
for part in (a, b):
    part['ep0'][24].update(active_contacts=0, hid_paired=1)
    part['ep0'][84].update(ws_ok=7, ws_error=0, gui_bits=3)
b['ep0'][24]['goodix_stage'] = 9
text = timeline(a, b)
assert text.count(' FD paired ') == 2 and ' GAP' not in text
assert '+0.000s seq=36 tick=36 FB goodix=unknown' in text
assert '+10.000s seq=164 tick=164 FB goodix=baseline' in text
assert ' EB ws_ok=7 ws_error=0 gui_bits=3' in text
assert ' FD unpaired ' in timeline(a, unpaired)
assert ' GAP' in timeline(a, dict(b, continuous=False))
def dpu(t, n, pos=2, fd=True):
    item=batch(t,12+128*n,active=fd)
    item['ep0'][pos].update(sync_calls=50+t,sync_edges=20+t,sync_software=0,dpu_programs=11,
                            dpu_latches=10+n,dpu_boot_returns=0,dpu_lost=0)
    return item

x,y=dpu(0,0,fd=False),dpu(10,1)
assert '50/20/0/11/10/0/0 -> 60/30/0/11/11/0/0' in show(capture([x,y])[1])
assert ' FE sync_calls=50 sync_edges=20' in timeline(x,y)
for broken in (b, dpu(10,1,3)):
    assert 'incomplete F9/FE pairs' in show(capture([x,broken])[1])
assert ' FE ' not in timeline(a,b)
y['ep0'][2]['dpu_latches']=3
assert 'counter decreased' in show(capture([x,y])[1])
assert ' FD unpaired ' in timeline(dict(a, ep0=a['ep0'][:1]),
                                   dict(a, ep0=a['ep0'][1:], rc=4))

def io_batch(i):
    item=batch(i*8,12+128*i)
    for p in item['ep0']:
        seq=p['seq']
        if seq%32==2:
            p.update(disk_pages=seq*8,demand_pages=seq*4)
        if seq%32==8:
            p.update(counter_hz=32000,ufs_ticks=2**32+seq*100,ufs_commands=seq)
    item['ep0'][32].update(s1_wait_ms=i*44085,s1_install_ms=i*1365,s1_revoke_ms=i*3111)
    item['ep0'][104].update(cq_short=i*9,cq_deadline=i*2,cq_backoff=0,cq_missed=0)
    item['ep0'][105].update(cq_mode=2,cq_hz=19200000,cq_timed=i*9,cq_requested_us=i*12,
                            cq_elapsed_us=i*18,cq_ge44=0,cq_fallbacks=0)
    return item

io_samples=[io_batch(i) for i in range(3)]
detail=timeline(*io_samples)
assert 'delta_from_seq=117 span_s=8.000 delta_cq_timed=9' in detail
assert 'requested_mean_us=1.33 elapsed_mean_us=2.00' in detail
assert 'delta_from_seq=44 span_s=8.000 delta_s1_wait_ms=44085' in detail
assert 'delta_from_seq=12 span_s=8.000 delta_ws_enter=0' in detail
assert 'delta_from_seq=130 span_s=8.000 physical_MiB=1.00 demand_MiB=0.50' in detail
assert 'delta_dpu_latches=1' in timeline(dpu(0,0), dpu(10,1))
assert 'delta_from_seq=' not in timeline(io_samples[0],dict(io_samples[1],rc=4))
for changes in (dict(cq_mode=1),dict(cq_hz=0),dict(cq_timed=True),dict(cq_elapsed_us=0)):
    invalid=io_batch(2)
    invalid['ep0'][105].update(changes)
    assert 'elapsed_mean_us=' not in timeline(io_samples[1],invalid)
empty=io_batch(1)
empty['ep0'][105].update(dict.fromkeys(api['CQ_WAIT'][2:],0))
assert 'delta_cq_timed=0' in timeline(io_samples[0],empty)
assert 'elapsed_mean_us=' not in timeline(io_samples[0],empty)
text=show(capture(io_samples)[1])
assert 'UFS E2 seq=34..258' in text and 'physical_MiB=7.00 demand_MiB=3.50' in text
assert 'batches=224 service_s=0.700' in text
assert 's1_wait_ms=44085 s1_install_ms=1365 s1_revoke_ms=3111' in text
assert 'cq_short=9 cq_deadline=2' in text and 'mean_us=2.00' in text
io_samples[1]['ep0'][105]['cq_mode']=1
del io_samples[1]['ep0'][32]['s1_wait_ms']
io_samples[0]['ep0'][60]['counter_hz']=1
text=show(capture(io_samples)[1])
assert 'mean_us=' not in text and 's1_wait_ms=' not in text and 'service_s=' not in text
assert text.count('comparison skipped')==3
assert 'UFS ' not in show(capture([io_samples[0],dict(io_samples[1],rc=3),io_samples[2]])[1])
print('UFS interior slots, 64-bit service time, missing counters, changed rates and gaps OK')

def during_stall():
    rows=[]
    for i in range(3):
        for j,keys in enumerate((api['TOUCH'],api['TOUCH_PATH'],api['TOUCH_LIVE'])):
            n=36+128*i+j
            rows.append((5*i,dict(dict.fromkeys(keys,i),seq=n,tick=n,hid_paired=1,goodix_stage=9)))
    return rows

stall=api['touch_during_stall']
assert 'seq=36..292 0.000-10.000s delta contact_frames=2 hid_down=2' in next(stall(during_stall()))
for pos,change in ((3,dict(hid_paired=0)),(3,dict(goodix_stage=137)),(4,dict(seq=167)),
                   (4,dict(touch_notify=3)),(5,dict(touch_loops=4)),(6,dict(hid_down=0))):
    rows=during_stall()
    rows[pos][1].update(change)
    assert not list(stall(rows))
assert not list(stall(during_stall()[:-1]))
assert not list(stall(during_stall()[:3]+during_stall()[6:]))
print('Paired HID inside unchanged F9, missing partners, resets and stopped workers OK')

def s1_batch(i):
    item=io_batch(i)
    item['ep0'][119].update(dict.fromkeys(api['S1_REVOKES'],i))
    item['ep0'][80].update(iova_pages=i*100,iova_releases=i*20)
    item['ep0'][116].update(map_calls=i*10,release_calls=i*10,lock_wait_ms=5611823+40*i,
                            update_us=i*90,publish_us=i*60,sync_us=i*350,validate_us=i*500)
    return item

samples=[s1_batch(i) for i in range(3)]
text=timeline(*samples)
assert 'delta_from_seq=131 span_s=8.000 delta_revoke_solo=1' in text
assert 'delta_revoke_joined=1 delta_revoke_answered=1' in text
assert 'UFS D8 seq=131..259' in show(capture(samples)[1])
assert 'delta_revoke_joined' not in timeline(samples[0],dict(samples[1],rc=4))
assert 'delta_from_seq=92 span_s=8.000 delta_iova_pages=100 delta_iova_releases=20' in text
assert 'delta_from_seq=128 span_s=8.000 delta_map_calls=10 delta_release_calls=10 delta_lock_wait_ms=40' in text
assert 'wait_mean_us=2000.00 measured_stages_mean_us=50.00' in text
assert 'UFS E0 seq=128..256' in show(capture(samples)[1])
empty=s1_batch(1)
empty['ep0'][116].update(map_calls=0,release_calls=0)
assert 'wait_mean_us=' not in timeline(samples[0],empty)
assert 'wait_mean_us=' not in timeline(samples[0],samples[2])
for bad in (dict(lock_wait_ms=10),dict(publish_us=True),dict(sync_us=None)):
    broken=s1_batch(1)
    broken['ep0'][116].update(bad)
    assert 'delta_map_calls' not in timeline(samples[0],broken)
    assert 'comparison skipped' in show(capture([samples[0],broken,samples[2]])[1])
print('F4 releases, E0 stages, concurrent waits, missing or reset S1 counters OK')


def launch_sample(item, offset, event, text):
    data = text.encode().ljust(96, b'\0')
    for part in range(4):
        item['ep0'][offset+part].update(event=event, part=part, chunk=data[24*part:24*part+24].hex())


def launch_text(*items):
    return '\n'.join(api['launch_windows'](capture(items)[1], 0))


old, cur, after = [io_batch(i) for i in range(3)]
launch_sample(old, 30, 1, 'MARK LAUNCH input=200 ms=220 ops=97 busy=1 warm=1')
launch_sample(cur, 10, 2, 'MARK GUI exec ms=450 pid=45 System Settings')
launch_sample(cur, 20, 3, 'MARK VM4K ms=501 free=912 goal=2000 avail=10240 wire=1 comp=10')
launch_sample(cur, 40, 4, 'MARK VM4K ms=6200 free=1 goal=2000 avail=100 wire=72 comp=19')
cur['ep0'][88].update(cpu0_khz=2460000,cpu1_khz=2600000,peak_deci_c=712,perf_error=0)
text = launch_text(old,cur,after)
assert 'warm=1 exec_ms=450 gap_ms=250' in text and 'seq=153' in text
assert 'n=1 min_free=912' in text and 'PDP seq=228' in text
assert 'E2 seq=130..258' in text and 'physical_MiB=4.00 demand_MiB=2.00' in text
assert 'E3 seq=136..264' in text and 'batches=128' in text
assert 'gap_ms=' not in launch_text(old,dict(cur,continuous=False),after)
assert 'gap_ms=' not in launch_text(old,dict(cur,entry=2),after)
left = dict(cur, ep0=cur['ep0'][:108])
right = dict(cur, ep0=cur['ep0'][108:])
assert 'physical_MiB=' not in launch_text(old,left,dict(right,rc=4),after)
assert 'physical_MiB=' not in launch_text(old,left,dict(right,unix_ns=80*10**9))
cur['ep0'][22]['disk_pages'] = 0
assert 'counter reset' in launch_text(old,cur,after)
# The final fragment of exec precedes the first E2/E3 slot. Do not
# accidentally count a later 128-packet window that excludes the event.
old, cur = io_batch(0), io_batch(1)
launch_sample(old, 114, 1, 'MARK GUI exec ms=450 pid=45 Example')
launch_sample(cur, 12, 2, 'MARK EXECBOOST input=201 exec=450 ms=510 warm=0')
text = launch_text(old,cur,after)
assert 'exec_ms=450 gap_ms=249' in text and 'seq=129' in text
assert 'E2 seq=98..226' in text and 'E3 seq=104..232' in text
print('Launch device time, delayed votes, bracketed host UFS cycles, resets and gaps OK')

def delayed_launch():
    items=[s1_batch(i) for i in range(5)]
    for i,item in enumerate(items):
        ms=100+8000*i
        item['ep0'][3].update(mach_ms=ms,raw_ticks=ms*19200,mach_ticks=ms*24000,clock_hz=19200000)
    launch_sample(items[3],18,1,'MARK LAUNCH input=12400 ms=12500 ops=121 busy=1 warm=0')
    launch_sample(items[3],26,2,'MARK GUI exec ms=12838 pid=45 System Settings')
    return items


items=delayed_launch()
text=launch_text(*items)
actual,delivery=text.split('Delivery only')
assert 'FF seq=143..271 mach_ms=8100..16100' in actual
assert 'E2 seq=130..290' in actual and 'E3 seq=136..296' in actual and 'E0 seq=128..384' in actual
assert 'FF seq=' not in delivery and 'E2 seq=386..514' in delivery
for ix,change in ((1,dict(mach_ms=None)),(1,dict(clock_hz=24000000)),(2,dict(mach_ms=8050)),
                  (2,dict(raw_ticks=0)),(2,dict(mach_ticks=1)),(2,dict(raw_ticks=16104*19200)),
                  (3,dict(mach_ms=500))):
    items=delayed_launch()
    items[ix]['ep0'][3].update(change)
    text=launch_text(*items)
    assert 'FF seq=' not in text and 'Delivery only' in text
items=delayed_launch()
items[2]['continuous']=False
assert 'FF seq=' not in launch_text(*items)
items=delayed_launch()
for item in items:
    item['ep0'][3].pop('mach_ms')
assert 'FF seq=' not in launch_text(*items)
print('Delayed exec delivery, FF device anchors, clock resets, dropped samples and invalid rates OK')

def thermal(*items):
    return '\n'.join(api['thermal_windows'](capture(items)[1],0))


left,right=io_batch(0),io_batch(1)
for i,it in enumerate((left,right)):
    it['ep0'][88].update(perf_version=0x40000,perf_error=0,perf_mode=4,
                         cpu0_khz=2899200,cpu1_khz=1747200,peak_deci_c=590+60*i)
    it['ep0'][24].update(contact_frames=45)
    launch_sample(it,11,100+i,'MARK OPP top=3628800/4608000 cap=3628800/4396800 prime4=4396800')
    launch_sample(it,41,105+i,'MARK DVFS ms=10001 n=2000 bg=1400 qos=45 cut=920 off=405 pk=751')
launch_sample(right,57,111,'MARK DVFS ms=11000 n=50 bg=20 qos=10 cut=31 off=30 pk=800')
launch_sample(right,65,112,'MARK OPP top=3000000/4000000 cap=2000000/4000000 prime4=4100000')
text=thermal(left,right)
assert text.count('MARK OPP')==1 and text.count('MARK DVFS')==1
live='MARK DVFS ms=239464 n=1956 bg=707 qos=128 cut=1688 off=558 pk=749'
assert api['dvfs_window'](live)==api['dvfs_window'](live+' g1f')==(239464,1956,707,128,1688,558,749)
assert not api['dvfs_window'](live+' g500')
assert api['dvfs_window'](live+' g1f/1c')==api['dvfs_window'](live)
assert not api['dvfs_window'](live+' g0/7a5')
assert not api['dvfs_window'](live.replace('cut=1688','cut=560')+' g3')
assert 'contact_frames=0@' in text and 'max_C=65.0' in text and 'over2496/2668.8MHz=2/0' in text
assert 'TSENS_C_min/mean/max=59.0/62.0/65.0' in text
assert 'samples_at_domain_peak=2/2' in text
right['ep0'][88]['cpu1_khz']=4396800
split=thermal(left,dict(right,continuous=False))
assert 'max_kHz=2899200/4396800' in split and 'samples_at_domain_peak=2/1' in split
right['ep0'][88]['cpu1_khz']=1747200
assert 'contact_frames=0@' not in thermal(left,dict(right,continuous=False))
right['ep0'][24]['contact_frames']=0
assert 'contact_frames=unknown' in thermal(left,right)
for key,bad in (('peak_deci_c',-1000),('peak_deci_c',2048),('perf_mode',6),('perf_error',1),
                ('perf_version',0),('cpu0_khz',False),('cpu1_khz',0)):
    save=right['ep0'][88][key]
    right['ep0'][88][key]=bad
    assert 'F1 valid=1 rejected=1 max_C=59.0' in thermal(left,right)
    right['ep0'][88][key]=save
print('CPU snapshots, TSENS, thermal counters, table bounds, malformed samples and USB cuts OK')

def idle_batches():
    items=[io_batch(i) for i in range(3)]
    for item in items:
        item['ep0'][24].update(hid_paired=1,hid_errors=0,active_contacts=0,hid_down=17,hid_up=4,
                              contact_frames=40,goodix_stage=9,touch_events=13327)
    items[1]['ep0'][88].update(perf_version=0x40000,perf_error=0,perf_mode=4,
                               cpu0_khz=1996800,cpu1_khz=1747200,peak_deci_c=536)
    # Split the host batches so F1 is received after the second FB.
    a,b,c=items
    return [a,dict(b,ep0=b['ep0'][:64]),dict(b,ep0=b['ep0'][64:],unix_ns=12*10**9),c]


assert '3 FB slots: n=1 over2000/2200MHz=0/0 TSENS_C_min/mean/max=53.6/53.6/53.6' in thermal(*idle_batches())
for key,value in (('touch_events',None),('active_contacts',1),('hid_down',18),('hid_paired',0),
                  ('goodix_stage',8),('hid_errors',1),('hid_up',3),('contact_frames',44)):
    items=idle_batches()
    items[1]['ep0'][24][key]=value
    assert '3 FB slots' not in thermal(*items)
items=idle_batches()
items[2]['continuous']=False
assert '3 FB slots' not in thermal(*items)
assert '3 FB slots' not in thermal(*idle_batches()[:-1])
print('Paired contact-free thermal samples reject missing slots, faults, touches and USB cuts OK')


a=io_batch(0)
launch_sample(a,8,0x10000001,'MARK DAILY POWER 24000 231 90 8872 4210 465 4800000 550000')
launch_sample(a,12,0x10000002,'MARK DAILY POWER 34000 139 -1 -1 4432 470 4741000 541000')
launch_sample(a,20,0x10000003,'MARK DAILY POWER 44000 139 50 -1 4432 470 4741000 541000')
power=list(api['power_windows'](next(iter(capture([a]).values())),0))
assert len(power)==3 and 'remaining=90%' in power[1] and 'USB_input_W=2.640' in power[1]
assert 'remaining=unavailable' in power[2] and 'USB_input_W=2.565' in power[2]
root=api['root_read_sample']
assert root('MARK ROOT BATCH b 2 7 2') == ('Root admission replies=11 standalone_groups=2 on_revoke=7 '
                                          'joined=2 publications_saved=9')
assert root('MARK ROOT BATCH 4 0 4 0').endswith('publications_saved=4')
for bad in ['0 0 0 0','4 5 0 0','4 1 1 3','5 1 0 4','4 1 5 0','1 1 0 0 a','100000000 3 1 1']:
    assert root('MARK ROOT BATCH '+bad) is None
assert root('MARK ROOT DMA 1 100 1 c0 60') == ('Root direct cumulative reads=1 pages=256 avg_KiB=1024.00 '
    'over_224KiB=1 wait_us_per_read=10.00 setup_teardown_us_per_read=5.00')
for bad_dma in ('0 0 0 0 0','1 100 0 ff ee','1 101 1 0 0','1 5 1 0 1','1 aa 1 10000000000000000 0'):
    assert root('MARK ROOT DMA '+bad_dma) is None
example='MARK ROOT READ n=20480 pages=169466 wide=163 wait_us=10671840 inv_us=58412'
assert root(example)==('Root staged cumulative reads=20480 pages=169466 avg_KiB=33.10 '
                       'over_224KiB=163 wait_us_per_read=521.09 invalidate_us_per_read=2.85')
assert root('MARK ROOT READ n=1 pages=256 wide=1 wait_us=1000 inv_us=70')
for bad in (example+'x', example.replace('n=20480','n=0'),example.replace('wide=163','wide=20481'),
            example.replace('pages=169466','pages=500'), example.replace('pages=169466','pages=2000000'),
            example.replace('10671840',str(1<<64))):
    assert root(bad) is None

def meter_test(tick=28800000, hz=19200000, pages=16584, demand=16385, error=0, cut=False):
    first, second = io_batch(0),io_batch(1)
    launch_sample(first,40,1,'MARK UFSMETER t=19200000 hz=19200000 p=200 d=1 err=0')
    launch_sample(second,40,2,f'MARK UFSMETER t={tick} hz={hz} p={pages} d={demand} err={error}')
    rows=capture([first,dict(second,continuous=not cut)])[1]
    return '\n'.join(api['meter_windows'](rows,0))


assert 'seconds=0.500000 physical_MB=67.109 demand_MB=67.109 physical_MB/s=134.22' in meter_test()
for opts in (dict(tick=19200000),dict(tick=10**10),dict(hz=0),dict(hz=24000000),
             dict(pages=2),dict(demand=0),dict(pages=2**32),dict(error=1),dict(cut=True)):
    assert 'physical_MB/s=' not in meter_test(**opts)
print('Meter: device time, decimal MB, host delay, missing data, fault, resets and USB gaps OK')

def numbered_meter(first=41,second=42,cut=False,legacy=False,ring=0):
    a,b=io_batch(0),io_batch(1)
    launch_sample(a,40,ring|1,'MARK UFSMETER t=19200000 hz=19200000 p=200 d=1 err=0' if legacy else
                  f'MARK METER2 q={first} t=19200000 h=19200000 p=200 d=1')
    launch_sample(b,40,ring|2,f'MARK METER2 q={second} t=21120000 h=19200000 p=16584 d=16385')
    return '\n'.join(api['meter_windows'](capture([a,dict(b,continuous=not cut)])[1],0))


assert 'seconds=0.100000 physical_MB=67.109 demand_MB=67.109 physical_MB/s=671.09' in numbered_meter()
for opts in (dict(first=39),dict(second=41),dict(second=40),dict(first=0,second=1),
             dict(first=2**32-1,second=2**32),dict(legacy=True),dict(cut=True)):
    assert 'physical_MB/s=' not in numbered_meter(**opts)
assert 'query discontinuity' in numbered_meter(second=44)
assert 'physical_MB/s=' in numbered_meter(ring=0x10000000)
assert 'physical_MB/s=' in numbered_meter(ring=0x30000000)
r=io_batch(0)
launch_sample(r,40,0x10000001,example)
assert 'over_224KiB=163' in '\n'.join(api['meter_windows'](capture([r])[1],0))
print('Numbered UFS snapshots: short pairs, duplicates, mixed versions, bad sequence and cuts OK')

def numbered_run():
    rows=[]
    pages=100
    for i in range(13):
        if i in (2,6,10):
            pages+={2:64,6:192,10:340}[i]*256
        q=i+14
        text=f'MARK METER2 q={q} t={(i+1)*1920000} h=19200000 p={pages} d={pages}'
        rows.append((0,dict(seq=i+123,meter_mark=text)))
    return rows


def combined(data):
    return '\n'.join(api['meter_windows'](data,0))


rows=numbered_run()
def detailed_meter(left='f',right='10',repeat=False):
    c=(0,dict(root_read_mark=f'MARK ROOT IO {left} 2 10 a b c d e f'))
    d=(0,dict(root_read_mark=f'MARK ROOT IO {right} 4 90 14 25 36 47 58 69'))
    return combined(rows[:2]+[c]+rows[2:3]+[d]*(2 if repeat else 1)+rows[3:])
assert 'q=15..16 root_direct=2 direct_MiB=0.50 mean_KiB=256.0' in detailed_meter()
assert all('root_direct=' not in data for data in
           (detailed_meter('e'),detailed_meter(right='20'),detailed_meter(repeat=True)))
assert root('MARK ROOT RATE ms=10 active=5 raised=10').endswith('increased_domain_requests=10')
assert root('MARK ROOT RATE ms=10 active=5 raised=11') is None
assert root('MARK ROOT RATE ms=10 active=0 raised=0') is None
assert 'three trials' in root('MARK ROOT SNOOP 1')
assert 'explicit' in root('MARK ROOT SNOOP 15')
assert 'disabled' in root('MARK ROOT SNOOP 3')
assert root('MARK ROOT SNOOP 0') is None
text=combined(rows)
assert '1x64MiB first q=15..16 seconds=0.100000 physical_MB=67.109' in text
assert '4x48MiB first q=19..20 seconds=0.100000 physical_MB=201.327' in text
assert '7x40MiB first q=23..24 seconds=0.100000 physical_MB=356.516' in text
assert text.count('low device coverage')==3 and text.count('extra reads')==1
for fail in (rows[1:],rows+[rows[-1]],rows[:2]+[(0,None)]+rows[2:],rows[:7]+rows[8:]):
    assert 'Possible complete' not in combined(fail)
for field,value in (('q=17','q=18'),('h=192','h=182'),('t=7680000','t=1'),('p=16484','p=0')):
    data=numbered_run()
    data[3][1]['meter_mark']=data[3][1]['meter_mark'].replace(field,value)
    assert 'Possible complete' not in combined(data)
print('Thirteen-query read test grouping rejects gaps, unrelated queries, bad clocks and resets OK')


def touch_batch(i, path=True, **changes):
    item=batch(i*8,12+128*i)
    fb=item['ep0'][24]
    fb.update(contact_frames=3592+73*i,active_contacts=0,hid_paired=1,
              hid_down=1882,hid_up=52,hid_errors=0,goodix_stage=9)
    fb.update(changes)
    if path:
        df=item['ep0'][25]
        df.update(dict.fromkeys(api['TOUCH_PATH'],0))
        df.update(touch_bad_points=2,touch_unconfirmed=73*i,touch_notify=1882)
    return item

def intervals(*batches):
    return '\n'.join(api['touch_intervals'](capture(batches)[1],1_700_000_000_000_000_000))

first,second,last=[touch_batch(i) for i in range(3)]
signal='contacts without new paired HID reports'
text=intervals(first,second,last)
assert text.count(signal)==2 and text.count('DF delta touch_bad_points=0 touch_unconfirmed=73')==2
match='unconfirmed delta matches contact frames'
assert text.count(match)==2
assert match not in intervals(first,touch_batch(1,False))
assert match not in intervals(first,touch_batch(1,hid_down=1883))
assert match not in intervals(first,touch_batch(1,contact_frames=3666))
paced=touch_batch(1)
paced['ep0'][25]['touch_paced']=1
assert match not in intervals(first,paced)
assert 'seq=36..164' in text and 'seq=164..292' in text
assert ' DF paired ' in timeline(first,second)
assert 'DF unavailable' in intervals(first,touch_batch(1,False))
assert signal in intervals(touch_batch(0,False),touch_batch(1,False))
assert signal not in intervals(touch_batch(0,hid_paired=0),second)
for extra in (dict(hid_up=53),dict(hid_down=1883),dict(hid_errors=1),dict(contact_frames=3592)):
    assert signal not in intervals(first,touch_batch(1,**extra))
for broken in (last,dict(second,rc=4),dict(second,continuous=False),dict(second,invalid=['crc']),
               touch_batch(1,hid_up=12),touch_batch(1,hid_paired=False),dict(second,entry=2)):
    assert 'No consecutive' in intervals(first,broken)
for gap in (None,dict(devices=[]),dict(first,ep0=[],rc=4)):
    assert 'No consecutive' in intervals(first,gap,second)
split=dict(first,ep0=first['ep0'][:25]),dict(first,ep0=first['ep0'][25:])
assert intervals(*split,second)==intervals(first,second)
assert 'No consecutive' in intervals(split[0],dict(devices=[]),split[1],second)
assert ' DF unpaired ' in timeline(split[1])
misplaced=touch_batch(1)
for field in api['TOUCH_PATH']:
    misplaced['ep0'][26][field]=misplaced['ep0'][25].pop(field)
assert 'DF unavailable' in intervals(first,misplaced)
decrease=touch_batch(1)
decrease['ep0'][25]['touch_notify']=1
assert 'DF counter decreased' in intervals(first,decrease)
assert 'DF delta' not in intervals(first,decrease)
print('FB/DF paired touch intervals, old captures, resets, bad samples and USB gaps OK')
def live_batch(i, loops=300, sends=10, returns=9, **extra):
    item=touch_batch(i,contact_frames=3592,**extra)
    item['ep0'][25]['touch_unconfirmed']=0
    item['ep0'][26].update(touch_loops=loops,touch_probes=42,touch_spi_errors=0,touch_frames=73,
                           touch_failures=1,touch_send_begin=sends,touch_send_end=returns)
    return item

start,stalled=live_batch(0),live_batch(1)
assert ' DC touch_loops=300' in timeline(start)
text=intervals(start,stalled)
assert 'DC delta touch_loops=0' in text and 'inside sink notification at both samples' in text
assert 'worker stopped' in intervals(start,live_batch(1,goodix_stage=0x89))
assert 'no loop progress' not in intervals(start,live_batch(1,goodix_stage=5))
assert 'no loop progress' not in intervals(start,live_batch(1,loops=480))
assert 'inside sink' not in intervals(start,live_batch(1,returns=10))
assert 'no loop progress' in intervals(live_batch(0,returns=10),live_batch(1,returns=10))
assert 'DC counter decreased' in intervals(start,live_batch(1,loops=255))
assert 'DC unavailable' in intervals(start,second)
for bad in (dict(stalled,entry=2),dict(stalled,invalid=['crc']),live_batch(2)):
    assert 'DC delta' not in intervals(start,bad)
split=dict(stalled,ep0=stalled['ep0'][:26]),dict(stalled,ep0=stalled['ep0'][26:])
assert intervals(start,*split)==text
assert 'DC delta' not in intervals(start,split[0],dict(devices=[]),split[1])
assert 'DC delta' not in intervals(start,touch_batch(1,False))
print('FB/DF/DC liveness, blocked sink, patient idle, stopped worker and USB gaps OK')
del a['ep0'][5]
assert 'observed=0' in show(capture([a, b])[1])
print('Desktop watchdog: FD, legacy, receive cutoff, USB isolation, gaps and resets OK')
