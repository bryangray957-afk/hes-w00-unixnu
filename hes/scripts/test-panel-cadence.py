from pathlib import Path
from runpy import run_path

android = run_path(str(Path(__file__).with_name('android-cadence.py')))
ns = 10_000_000
ring = [i * ns for i in range(1, 402)]
assert list(android['parse'](['10000000', '1 0 2', '1 9223372036854775807 2',
                              '1 21 2', '1 21 3', '1 20 4'])) == [(ns, [20, 21])]
snapshots = [(ns, ring[:60]), (ns, []), (ns, ring[:60])]
snapshots += [(ns, ring[k:k+100]) for k in range(50, 400, 50)]
assert not list(android['windows'](snapshots, live=True))
snapshots.append((ns, ring[-32:] + [i * ns for i in range(402, 462)]))
assert list(android['windows'](snapshots, live=True)) == [(61*ns, 461*ns, ns, (ns,)*400)]
assert not list(android['windows']([(ns, ring[:300]), (ns//2, ring[-150:])]))
assert not list(android['windows']([(ns, ring[:300]), (ns, ring[300:])]))

script = run_path(str(Path(__file__).with_name('panel-cadence.py')))
legacy, activity = script['legacy'], script['activity']

def power_pair():
    packets = [(i/24.,dict(seq=i)) for i in range(256)]
    for offset in (0,128):
        def put(slot, **kw):
            packets[offset+slot][1].update(kw)
        put(14,dpu_lost=0,dpu_boot_returns=0,dpu_latches=100,sync_edges=111)
        put(15,clock_hz=19200000,mach_ms=120000+offset*40)
        put(16,gpu_submissions=12)
        put(36,hid_paired=1,active_contacts=0,hid_errors=0,contact_frames=11,hid_up=3)
        put(100,perf_version=0x40000,perf_error=0,perf_mode=0,perf_sets=36,
            cpu0_khz=384000,cpu1_khz=576000,peak_deci_c=506)
        put(120,mcq_error=0,storage_fault=0,commands=100+offset)
    return packets


power = script['power_windows']
assert list(power(power_pair())) == [
    'STILL ms=120000..125120 commands=128 sets=0 cpu_khz=384000/576000 last_TSENS_C=50.6']
for slot,key,value in ((14,'dpu_latches',101),(14,'sync_edges',112),(14,'dpu_lost',1),
                       (15,'mach_ms',7000),(16,'gpu_submissions',13),(36,'hid_up',4),
                       (36,'contact_frames',20),(36,'active_contacts',1),(36,'hid_paired',0),
                       (100,'perf_error',1),(100,'perf_sets',3),(120,'commands',0),(120,'storage_fault',1)):
    packets=power_pair()
    packets[128+slot][1][key]=value
    assert not list(power(packets))
packets=power_pair()
del packets[63]
assert not list(power(packets))


def capture(events):
    return [(i, dict(critical_id=i+1, display_mark=s)) for i, s in enumerate(events)]


def stamp(ms):
    return f'MARK VM4K ms={ms} free=10654 goal=16000 avail=283194 wire=551513 comp=16340'


transfers = script['transfers']
start = 'MARK ROWS 32 audit=0 us=1050/1333'
done = 'MARK DPU PRESENT 32 ok=1 us=15144'
timed = done + ' polls=14 yield_us=1740'
assert next(transfers(capture([start,done]))).endswith('rows_us=2383 present_us=15144 synchronous')
assert 'yield_to_confirmation_us=13404' in next(transfers(capture([start,stamp(5),timed])))
assert 'timer_drain' in next(transfers(capture([start,done+' polls=1 yield_us=0'])))
assert not list(transfers(capture([start,'MARK DPU REVERT 1 2 3',timed])))
assert not list(transfers(capture([start,stamp(10),timed])[::2]))
assert 'polls=56' in next(transfers(capture([start,timed.replace('polls=14','polls=56')])))
for wrong in ['ok=0','us=0','polls=57','yield_us=15145','yield_us=','id=4']:
    original = dict(ok='ok=1',us='us=15144',polls='polls=14',yield_us='yield_us=1740',id='32')
    assert not list(transfers(capture([start,timed.replace(original[wrong.split('=')[0]],wrong)])))


# 3,600 INTF ticks, 600 flips. The host time is deliberately unrelated.
events = [stamp(0), 'MARK DPU FP16 1 0 1000']
events += [stamp(1000*i) for i in range(1, 61)]
events += ['MARK DPU FP16 259 1 1e10', stamp(61000)]
rows = capture(events)
line, = legacy(rows)
assert list(legacy(capture(events[:-2]+['MARK DPU RGBA16 259 5 1e10', stamp(61000)]))) == [line]
assert 'delta=3600' in line and 'interface_Hz~59.02..61.02' in line and 'latches/s~9.84..10.17' in line
for broken in (rows[:5]+rows[6:], rows[:9]+[(9,None)]+rows[10:], rows[:-1],
               capture(events[:20]+[stamp(500)]+events[20:]),
               capture(events[:30]+['MARK DPU LOST 0 0 0']+events[30:]),
               capture(events[:30]+['MARK DPU START 3 1 1']+events[30:])):
    assert not list(legacy(broken))
for msg in ('MARK DPU FP16 259 0 ffffffff', 'MARK DPU FP16 259 0 fff', 'MARK DPU FP16 259 6 1e10',
            'MARK DPU FP16 1 1 1e10', 'MARK DPU FP16 259 1 1e10extra'):
    assert not list(legacy(capture(events[:-2]+[msg, stamp(61000)])))


def sample(k):
    t = k*8
    seq = k*128
    return [(t, dict(seq=seq+14, dpu_latches=13+80*k, dpu_lost=0, dpu_boot_returns=0, sync_software=0)),
            (t, dict(seq=seq+15, clock_hz=19200000, raw_ticks=19200000*(1+5*k))),
            (t+1,dict(seq=seq+36, contact_frames=112*k, hid_up=1+k, active_contacts=1,
                      hid_paired=1, hid_errors=0))]


assert 'latches/s~16.00' in next(activity(sample(0)+sample(1)))
first,second=sample(0),sample(1)
first[0][1]['sync_edges']=90
second[0][1]['sync_edges']=690
row=next(activity(first+second))
assert 'sync_edges/s~120.00' in row and 'latches/s~16.00' in row
second[0][1]['sync_edges']=60
assert 'sync_edges/s' not in next(activity(first+second))
second[0][1].update(sync_edges=690,sync_software=1)
assert 'sync_edges/s' not in next(activity(first+second))
assert not list(activity(sample(0)+sample(2)))
assert not list(activity(sample(0)+[(4,None)]+sample(1)))
assert not list(activity(sample(0)+sample(1)[::2]))
quiet=sample(1)
quiet[2][1].update(contact_frames=0,hid_up=1)
assert not list(activity(sample(0)+quiet))
still,=activity(sample(0)+quiet,include_quiet=True)
assert 'counter_ms=1000..6000' in still and 'latches/s~16.00' in still and 'contacts=0' in still
quiet[0][1]['dpu_latches']=13
assert 'latches/s~0.00' in next(activity(sample(0)+quiet,include_quiet=True))
assert not list(activity(sample(0)+[(4,None)]+quiet,include_quiet=True))
rollback=sample(2)
rollback[2][1]['contact_frames']=0
assert not list(activity(sample(1)+rollback,include_quiet=True))
for i, key, value in ((0,'dpu_lost',1), (0,'dpu_latches',5), (1,'raw_ticks',-1),
                      (1,'clock_hz',1), (2,'contact_frames',0), (2,'hid_errors',1), (2,'hid_paired',0)):
    bad = sample(1)
    bad[i][1][key] = value
    assert not list(activity(sample(0)+bad))
runtime = script['runtime']
def cad(ms, n, flips, short, long, other, slow, wait, extra):
    return 'MARK DPU CAD ' + ' '.join(f'{x:x}' for x in (ms,n,flips,short,long,other,slow,wait,extra))
a = cad(10000,500,50,30,10,1,5,401,40)
b = cad(14000,740,170,315,11,3,35,2141,520)
quiet = script['quiet_windows']
quiet_end = cad(70000,4100,51,30,10,1,5,408,3641)
def quiet_rows(end=quiet_end):
    rows = capture([a, '', '', '', '', end])
    for i,(ms,peak) in enumerate([(12000,700),(22000,475),(36000,486),(70001,800)],1):
        rows[i][1]['perf_mark'] = f'MARK DVFS ms={ms} n=3 bg=3 qos=0 cut=2 off=0 pk={peak}'
    return rows
interval, = quiet(quiet_rows())
assert 'INTF1_ac/s=60.00 INTF1_a4/s=60.02' in interval
assert 'DVFS_windows=2 samples=6 TSENS_peaks_C=47.5..48.6' in interval
assert 'TSENS_peaks_C=n/a' in next(quiet(capture([a,quiet_end])))
for end in (b, cad(70000,4100,51,30,10,1,5,408,3666),
            cad(70000,4100,111,30,10,1,5,408,3640), cad(70000,4100,49,30,10,1,5,408,3640)):
    assert not list(quiet(quiet_rows(end)))
assert not list(quiet(quiet_rows()[:2]+quiet_rows()[3:]))
assert not list(quiet(capture([a,'MARK DPU REVERT f 0 0',quiet_end])))
assert not list(quiet(capture([a])+[(1,None)]+capture([quiet_end])))
broken = quiet_rows()
broken[2][1]['perf_mark'] += ' truncated'
assert 'DVFS_windows=0' in next(quiet(broken))
registers,line = runtime(capture([a,'MARK DPU INTF 80000002 0 180088',b]))
assert '80000002/0/180088' in registers
assert '8.33/16.67/other_ms=285/1/2' in line and 'INTF1_ac/s=60.00 INTF1_a4/s=120.00' in line
assert 'latches/s=30.00' in line and 'mean_program_to_confirm_ms~14.50' in line
assert 'ge16.67ms=30' in line
hi_a,hi_b=(entry.replace(' CAD ',' CAD165 ') for entry in (a,b))
assert '6.06/16.67/other_ms=' in next(runtime(capture([hi_a,hi_b])))
assert not list(runtime(capture([a,hi_b])))
assert list(runtime(capture(['MARK DPU IDLERATE 37 2a e000e'])))==[
    'IDLERATE low TE_periods=42 INTF1_ac=14 INTF1_a4=14']
assert not list(runtime(capture(['MARK DPU IDLERATE 37 2a e0015'])))
check_rate=run_path(str(Path(__file__).with_name('check-panel-rate.py')))['assess']
high_boot=[('HERTZ',60,0,0),('DCSSEQ',13,13,0),('RATECHECK',60,165,165),
           ('AUTOCOUNT',0,6,6),('AUTOCOUNT',1,12,12),('AUTOCOUNT',2,12,12),
           ('AUTORESULT',2,0x80000001,165),('RATE',165,0,0),('START',3,1,1)]
assert '均为 165 Hz' in check_rate(high_boot)
for i in range(len(high_boot)):
    assert '均为 165 Hz' not in check_rate(high_boot[:i]+high_boot[i+1:])
assert '证据不完整' in check_rate(high_boot[:5]+[('AUTOCOUNT',2,12,6)]+high_boot[6:])
probe = ['MARK DPU AUTOCOUNT 0 6 6', 'MARK DPU AUTOCOUNT 1 b c',
         'MARK DPU AUTOCOUNT 2 c d', 'MARK DPU AUTORESULT 2 80000001 78']
base, first, second, result = runtime(capture([a, *probe, b]))
assert 'TE_periods=12 INTF1_ac=6 INTF1_a4=6' in base
assert 'INTF1_ac=11 INTF1_a4=12' in first and 'counts_in_range=1' in second
assert 'driver=confirmed register=0x80000001 selected_TE_Hz=120' in result
assert 'counts_in_range=0' in next(runtime(capture(['MARK DPU AUTOCOUNT 1 6 6'])))
assert 'phase=restore' in next(runtime(capture(['MARK DPU AUTOCOUNT 3 5 7'])))
assert 'register=unavailable' in next(runtime(capture(['MARK DPU AUTORESULT 5 ffffffff 78'])))
idle,wake=runtime(capture(['MARK DPU IDLERATE 3c 1e f000f','MARK DPU IDLERATE 78 2fd 80000001']))
assert idle.endswith('TE_periods=30 INTF1_ac=15 INTF1_a4=15') and 'idle_ms=765' in wake
assert not list(runtime(capture(['MARK DPU IDLERATE 3c 1e 1e000f','MARK DPU IDLERATE 78 2fd 80000002'])))
hint=script['rate_hint']
for hz in (60,90,120,165,185,240):
    one,two=(row.replace(' CAD ',f' CAD{hz} ') for row in (a,b))
    assert hint(1,one)==hz
    assert f'confirm_ge{2000/hz:.2f}ms=' in next(runtime(capture([one,two])))
    if hz!=165:assert not list(runtime(capture([hi_a,two])))
    assert hint(1,f'MARK DPU DFPS 78 {hz:x} 1')==1
assert hint(120,hi_a.replace('CAD165','CAD200'))==120
assert hint(165,'MARK DPU DFPS 3c d 0')==165 and hint(165,'MARK DPU DFPSOK a5 3c 1')==60
assert hint(60,'MARK DPU DFPSBACK 11 d 3c')==60 and hint(60,'MARK DPU DFPSOK 3c a5 2')==165
assert hint(165,'MARK DPU DFPSOK a5 1 2')==165 and hint(60,'MARK DPU DFPSREST a5 2 1')==165
assert list(runtime(capture(['MARK DPU DFPS 3c d 0','MARK DPU DFPSOK a5 3c 1',
                             'MARK DPU DFPSOK 3c a5 2'])))==[
    'DFPS TE confirmed 165->60 Hz change=1','DFPS TE confirmed 60->165 Hz change=2']
for broken in ('COUNT 4 6 6', 'RESULT 6 80000001 78', 'COUNT 2 c', 'RESULT 2 80000001 78xx'):
    assert not list(runtime(capture([a,'MARK DPU AUTO'+broken,b])))
assert not list(runtime(capture([a,stamp(12450),b])[::2]))
for stop in ('MARK DPU CAD a', 'MARK DPU TE_FAIL 1 2 3', 'MARK DPU REVERT f 0 0'):
    assert not list(runtime(capture([a,stop,b])))
assert list(runtime(capture([a,'MARK DPU CANCEL 1 1 2 0',b])))==[
    'CANCEL pending=1 transferred=1 validated=2 deferred=0']
assert not list(runtime(capture([a,'MARK DPU CANCEL 1 1 9 0',b])))
assert not list(runtime(capture([a,a.replace('1f4','ffffffff'),b])))
assert not list(runtime(capture([a,cad(14000,740,170,29,11,3,35,2141,520)])))
assert not list(runtime(capture([b,a])))

phases = script['phases']
take='MARK DPU PASS 3e8 80 3d 3c 1 2f'
miss='MARK DPU MISS 3e8 1 0 0 0 0 0 0 40 2'
line,=phases(capture([take,miss]))
assert 'attempted=128 queued=61 confirmed=60 evictions=1 mapping_reuse=47' in line
assert 'route=64 warm=2' in line
for broken in (miss+' 0',miss.replace('3e8','3e9'),miss[:-2],miss[:-1]+'3'):
    assert not list(phases(capture([take,broken])))
assert not list(phases(capture([take,'',miss])[::2]))
assert not list(phases(capture([take.replace(' 3c ',' 3e '),miss])))
assert 'evacuate' in next(phases(capture(['MARK DPU EVICT_FAIL'])))
stable='MARK DPU STABLE c2 c6 2da3'
assert 'disabled prior_flip=194 flip=198' in next(phases(capture([stable])))
routes=['MARK DPU PRIVATE c2 a 2','MARK DPU REJOIN cd b 2']
assert list(phases(capture(routes)))==['DIRECT private flip=194 confirmed=10 fallback_id=2',
                                      'DIRECT resumed flip=205 confirmed=11 fallback_id=2']
assert not list(phases(capture(['MARK DPU PRIVATE 1 2 3',stable[:-1]+'z',stable+' 1'])))
assert len(list(phases(capture([take,stable,miss]))))==1
cost = 'MARK DPU COST 3e8 1388 5 5a0 900 2d00 80 9 0 23 131 1 d40 31'
pipe0 = 'MARK DPU PIPE 3e8 a 8 7 1 1 0'
pipe1 = 'MARK DPU PIPE 1388 64 61 60 2 5 0'
assert list(phases(capture(['MARK DPU ROTATE 1388 10 20 3','MARK DPU ROTATE 1388 4 4 9'])))==[
    'ROTATE ms=5000 totals GPU_copy=16 direct=32 paired=45 full_confirmation=3']
first, second = phases(capture([pipe0, cost, pipe1]))
assert 'source_rect=1440x2304 stride=11520 FP16 full async=1' in first
assert 'map=9 global_wait=0 source_check=35 flush=305 slot=1 copy=3392 recheck_and_program=49' in first
assert 'queued=90 armed=89 paired_edges=89 next_slot_waits=1 extra_wait_ms~4' in second
assert 'sync=page' in first
region_view=cost.replace('1388 5 ','1388 d ')
for count in (0,1,127,128):
    row,=phases(capture([region_view+f' v{count:x}']))
    assert row.endswith(f'same_read_map={count}/128')
for bad in (cost+' v0',region_view+' v81',region_view+' v10000',region_view+' v',region_view+' v0 v1'):
    assert not list(phases(capture([bad])))
for path, queued in (('d',1),('9',0)):
    region = cost.replace('1388 5 ',f'1388 {path} ')
    item, = phases(capture([region]))
    assert f'async={queued} sync=region' in item
    for field in ('5a0','900','2d00'):
        assert not list(phases(capture([region.replace(field,'333')])))
for path, label in ((0,'BGRA full'),(1,'FP16 full'),(2,'BGRA scaled'),(3,'FP16 scaled')):
    text, = phases(capture([cost.replace('1388 5 ',f'1388 {path} ')]))
    assert label+' async=0' in text and text.endswith('recheck=49')
for old, new in (('1388','1387'),('1388','ffff'),('1388 5 ','1388 7 '),
                 ('2d00','2cff'),('d40','100000'),(' 80 ',' 7 '),(' 31',''),(' 31',' 31x')):
    assert not list(phases(capture([cost.replace(old,new)])))
assert not list(phases(capture([pipe0,cost,pipe1])[::2]))
for bad in ('MARK DPU PIPE 1', 'MARK DPU LOST a 0 1', 'MARK DPU AUTORESULT 3 0 1'):
    assert not list(phases(capture([pipe0,bad,pipe1])))
for old,new in (('1388','1387'),('61','65'),(' 60 ',' 62 '),(' 2 ',' 61 '),(' 5 0',' 5 1')):
    assert not list(phases(capture([pipe0,pipe1.replace(old,new)])))
warning, = phases(capture([pipe0,'MARK DPU HOLD_FAIL 1 2 3',pipe1]))
assert 'guard failed' in warning
def window(start,n,hz=120):
    dt=4000000//n
    values=(start,start+4000,n,hz,dt//4,2000,3000,dt-dt//4-5000,30,0,n-10,0,1)
    return 'MARK DPU FLOW '+' '.join(f'{x:x}' for x in values)

budgets=script['budgets']
one,two=window(5000,200),window(9000,400)
rate165='MARK DPU RATE a5 0 0'
fast_pressure='MARK DPU PRESSURE 1388 2328 290 10 8 50'
assert not list(script['frame_intervals'](capture([fast_pressure])))
assert 'latches/s=164.00' in next(script['frame_intervals'](capture([rate165,fast_pressure])))
assert not list(script['frame_intervals'](capture([rate165,'MARK DPU RATE 78 0 0',fast_pressure])))
fast_flow='MARK DPU FLOW 1388 2328 294 a5 0 0 0 17ac 1 0 1 0 0'
assert script['flow_window'](fast_flow)[:4]==(5000,9000,660,165)
assert not script['flow_window'](fast_flow.replace(' a5 ',' 78 '))
pipeline=script['pipeline_windows']
def moving(a,hz,n,us,gap,tail):
    fields=(a,a+4000,hz,n,us,n-1,1,24000,gap,500,200,tail)
    return 'MARK DPU DRAG '+' '.join(f'{x:x}' for x in fields)
drag1=moving(1000,120,300,3000000,1300,8000)
drag2=moving(5000,120,100,1200000,3300,8000)
drag3=moving(9000,165,400,3200000,1300,6000)
def drags(*events):
    return list(script['drag_intervals'](capture(events)))
agg=drags(drag2,drag1,drag1,drag3)
assert len(agg)==5 and 'moving_ms=4200.000 frames=400 latches/s=95.24' in agg[-2]
assert 'ge20ms=2' in agg[-2] and 'validation_us=1800.0' in agg[-2]
assert 'min_window_fps=83.33 min_moving_ms=1200.000 min_ms=5000..9000' in agg[-2]
assert 'max_window_fps=100.00 max_moving_ms=3000.000 max_ms=1000..5000' in agg[-2]
assert 'min_window_fps=125.00' in agg[-1] and 'max_window_fps=125.00' in agg[-1]
tied=drags(moving(5000,120,10,100000,1300,8000),moving(9000,120,100,1000000,1300,8000))[-1]
assert 'min_ms=9000..13000' in tied and 'max_ms=9000..13000' in tied
assert 'Hz=165 windows=1' in agg[-1] and 'latches/s=125.00' in agg[-1]
assert drags(drag1,moving(1500,120,200,2000000,1300,8000))==['DRAG_EXCLUDED conflicted=2']
assert drags(drag1,moving(1000,120,200,2000000,1300,8000))==['DRAG_EXCLUDED conflicted=1']
assert not drags(drag1[:-3],moving(5000,120,100,1200000,3300,7990))
details=drags(drag1+' x1/1770/fa0/7d0/2ee0',drag2+' x0/3e8/3e8/7d0/4e20')
assert 'gt10ms=2 programmed_after_period=1/2 slow_validation_us=3500.0' in details[-1]
assert 'slow_confirm_us=16000.0' in details[-1]
assert not drags(drag1+' x2/1770/fa0/7d0/2ee0',drag2+' x0/1/2/3/4')
assert not drags(drag1+' x1/2/3/4',drag2+' x1/1/2/3/ffff')
assert list(pipeline(capture(['MARK DPU BLANK 1 aa 2c7','MARK DPU BLANK 2 aa 2c7'])))==[
    'BLANK ms=711 confirmed_dark=1 latches=170']
assert list(pipeline([(1,dict(perf_mark=mark)) for mark in (
    'MARK GMU DDR ms=722 422=12 646=90','MARK GMU DDR ms=723 422=0 646=0',
    'MARK GMU DDR ms=720 422=12 646=90 extra','MARK GMU DDR denied')]))==[
    'DDR end_ms=722 retired_422_BW5=12 retired_646_BW7=90','DDR rejected, extra requests disabled']
assert list(pipeline([(1,dict(perf_mark='MARK GMU DDR ms=724 422=0 646=0 ui=4'))]))==[
    'DDR end_ms=724 retired_422_BW5=0 retired_646_BW7=0 handoff_646=4']
assert list(pipeline([(1,dict(perf_mark=mark)) for mark in (
    'MARK GMU STEP ms=1000 active=2 ack826=41','MARK GMU STEP ms=1001 active=0 ack826=0',
    'MARK GMU STEP ms=1010 active=2 ack826=6 open=1','MARK GMU STEP ms=1011 active=2 ack826=6 open=3',
    'MARK GMU STEP ms=1002 active=0 ack826=4294967296','MARK GMU 826 denied')]))==[
    'STEP end_ms=1000 active_samples=2 retired_826_BW9=41',
    'STEP end_ms=1010 active_samples=2 retired_826_BW9=6 open_samples=1',
    'GPU 826 MHz vote declined, disabled for this boot']
assert list(pipeline([(1,dict(perf_mark=mark)) for mark in (
    'MARK GMU motion ms=1002 n=31 high=9 ack902=145 die=612',
    'MARK GMU motion ms=1003 n=0 high=0 ack902=2 die=0',
    'MARK GMU motion ms=1004 n=1 high=2 ack902=0 die=599',
    'MARK GMU motion ms=1005 n=3 high=2 ack902=1 die=650',
    'MARK GMU motion ms=1006 n=0 high=0 ack902=0 die=0',
    'MARK GMU motion ms=1007 n=27 high=18 ack902=67 die=520 t10/a',
    'MARK GMU motion ms=1008 n=27 high=18 ack902=67 die=520 t13/a',
    'MARK GMU motion ms=1009 n=27 high=18 ack902=67 die=520 t10/',
    'MARK GMU motion denied')]))==[
    'MOTION end_ms=1002 high_samples=9/31 retired_902_BW9=145 eligible_TSENS5_max_C=61.2',
    'MOTION end_ms=1003 high_samples=0/0 retired_902_BW9=2 eligible_TSENS5_max_C=unknown',
    'MOTION end_ms=1007 high_samples=18/27 retired_902_BW9=67 eligible_TSENS5_max_C=52.0 tail_high=16 WS_vote_attempts=10',
    'MOTION rejected, 902 MHz requests disabled']
for step,count in (('6900',1),('6906',64),('6909',512),('690b',2048),('2',0),('690f',0)):
    mark='MARK WS METAL pid=113 step='+step
    assert list(pipeline([(1,dict(perf_mark=mark))]))==(
        [f'WS_SUBMIT pid=113 worker_queued_at_least={count}'] if count else [])
for step,reason in (('6b00','external_update'),('6b01','retained_surface'),('6b02',None)):
    mark='MARK WS METAL pid=113 step='+step
    assert list(pipeline([(1,dict(perf_mark=mark))]))==(
        [f'WS_FENCE pid=113 observed={reason}'] if reason else [])
assert list(pipeline(capture(['MARK DPU FENCE ready'])))==['PRODUCER_WAKE observed=1']
press='MARK DPU TAP 3e8 7530 1388 3e8 fa0 2'
assert list(pipeline(capture([press,'MARK DPU TAP 44c 0 0 3e8 7148 1',press[:-1]+'1',
                              press[:-1]+'4',press.replace('7530','ffffffff'),press+' 0'])))==[
    'TAP ms=1000 next_us=40000 validation=30000 wait=5000 prepare=1000 latch=4000 prevalidated=0 producer_retry=1',
    'TAP ms=1100 next_us=30000 validation=0 wait=0 prepare=1000 latch=29000 prevalidated=1 producer_retry=0']
def memlat(mark):
    return list(pipeline([(1,dict(perf_mark='MARK MEMLAT '+mark))]))
assert memlat('UI hold=120')==['MEMLAT initial_request hold_ms=120']
readback='rc=0 p=35 st=0 seq=88 mode=0 valid=7ff bad=0 rb=0'
assert memlat(readback)==['MEMLAT initial_readback=11/11 seq=88']
assert not memlat(readback[:-1]) and not memlat(readback.replace('7ff','7fe'))
assert not memlat(readback.replace('bad=0','bad=1'))
assert memlat('rc=0 p=33 st=0 seq=99 mode=1 valid=0 bad=0 rb=0')==['MEMLAT first_ack=high seq=99']
assert memlat('rc=0 p=33 st=0 seq=110 mode=0 valid=0 bad=0 rb=0')==['MEMLAT first_ack=adaptive seq=110']
assert memlat('rc=-6 p=33 st=-3 seq=90 mode=-1 valid=0 bad=0 rb=-2')==[
    'MEMLAT fault rc=-6 param=33 status=-3 seq=90 mode=-1 rollback=-2']
work='MARK DPU WORK 1001 9/1ff 1/2 3/4 5/6 7/8'
assert list(pipeline(capture([work,work[:-1],work.replace('1ff','200')])))==[
    'WORK end_ms=4097 interval_WS_submits=128 GMEM=9 SYSMEM=511+ small_direct=1 post_direct=2 '
    'tiles_narrowed=3 nominal_MiB_saved=4 fb_GMEM=5 fb_SYSMEM=6 large_FP16_GMEM=7 large_FP16_SYSMEM=8']
cost='MARK GMU motion ms=1007 n=27 high=18 ack902=67 die=520 t10/a c1b'
grouped=work.replace('WORK','WK19').replace('9/1ff','100/1ff')
assert list(pipeline(capture([grouped,grouped.replace('1ff','200')])))==[
    'WORK end_ms=4097 interval_WS_submits=128 GMEM=256..263 SYSMEM=2296+ color_direct=1 fb_direct=2 '
    'tiles_narrowed=3 nominal_MiB_saved=4 fb_GMEM=5 fb_SYSMEM=6 large_FP16_GMEM=7 large_FP16_SYSMEM=8']
slice_work=grouped.replace('WK19','WK20')
assert list(pipeline(capture([slice_work,slice_work.replace('1ff','200')])))==[
    'WORK end_ms=4097 interval_WS_submits=128 GMEM=256..263 SYSMEM=2296+ color_direct=1 fb_direct=2 '
    'slice_tiles=3 slice_body_sites=4 fb_GMEM=5 fb_SYSMEM=6 large_FP16_GMEM=7 large_FP16_SYSMEM=8']
chain_work=grouped.replace('WK19','WK21')
assert list(pipeline(capture([chain_work,chain_work.replace('1ff','200')])))==[
    'WORK end_ms=4097 interval_WS_submits=128 GMEM=256..263 SYSMEM=2296+ color_direct=1 fb_direct=2 '
    'slice_tiles=3 ccu_reuse=4 fb_GMEM=5 fb_SYSMEM=6 large_FP16_GMEM=7 large_FP16_SYSMEM=8']
wide_work=chain_work.replace('WK21','WK22')
assert list(pipeline(capture([wide_work,wide_work.replace('1ff','200'),wide_work.replace('WK22','WK99')])))==[
    'WORK end_ms=4097 interval_WS_submits=128 GMEM=256..263 SYSMEM=2296+ color_direct=1 fb_direct=2 '
    'slice_tiles=3 ccu_reuse=4 fb_GMEM=5 large_FP16_fb_GMEM=6 large_FP16_GMEM=7 wide_direct=8']
turnip_work=wide_work.replace('WK22','WK23')
assert list(pipeline(capture([turnip_work,turnip_work.replace('1ff','200')])))==[
    'WORK end_ms=4097 interval_WS_submits=128 GMEM=256..263 SYSMEM=2296+ unused_colors=1 fb_direct=2 '
    'slice_tiles=3 empty_tiles=4 fb_GMEM=5 large_FP16_fb_GMEM=6 large_FP16_GMEM=7 ordered_fetch_edges=8']
cost_work=turnip_work.replace('WK23','WK24')
ordered_work=cost_work.replace('WK24','WK25')
assert list(pipeline(capture([ordered_work,ordered_work.replace('1ff','200')])))==[
    'WORK end_ms=4097 interval_WS_submits=128 GMEM=256..263 SYSMEM=2296+ early_color=1 early_fetch=2 '
    'tiled_edges=3 tiled_clips=4 large_fb_auto=5 large_FP16_fb_GMEM=6 large_FP16_GMEM=7 large_fb_barrier=8']
mixed_work=ordered_work.replace('WK25','WK26')
prefix_work=mixed_work.replace('WK26','WK27')
list_work=prefix_work.replace('WK27','WK31')
assert list(pipeline(capture([list_work+' l9/10 jc/7'])))[0].endswith(' adjacent_fetch=12 merged_fetch=7')
assert list(pipeline(capture([list_work+' l9/10 jc/7 c11'])))[0].endswith(' merged_fetch=7 compact_tiles=17')
assert list(pipeline(capture([list_work+' l9/10 rc/7 c11'])))[0].endswith(
    ' sparse_fb_direct=12 large_FP16_4Mpix=7 compact_tiles=17')
assert not script['gpu_work'](list_work+' l9/10 rc/7')
assert not script['gpu_work'](list_work+' l9/10 rc/7 j3/2 c1')
assert not list(pipeline(capture([list_work+' l9/10 jc/7 c200',list_work+' c1'])))
assert not list(pipeline(capture([list_work+' l9/10 j200/1'])))
assert not list(pipeline(capture([list_work+' jc/7'])))
assert list(pipeline(capture([list_work+' l9/10',list_work+' l9/200',prefix_work+' l8/3'])))==[
    list(pipeline(capture([list_work])))[0]+' disjoint_passes=9 tiles_skipped=16']
assert list(pipeline(capture([prefix_work])))==[list(pipeline(capture([mixed_work])))[0].replace('mixed_edges','prefix_edges')]
assert list(pipeline(capture([mixed_work,mixed_work.replace('1ff','200')])))==[
    'WORK end_ms=4097 interval_WS_submits=128 GMEM=256..263 SYSMEM=2296+ early_color=1 early_fetch=2 '
    'tiled_edges=3 tiled_clips=4 mixed_edges=5 large_FP16_fb_GMEM=6 large_FP16_GMEM=7 large_fb_barrier=8']
assert list(pipeline(capture([cost_work,cost_work.replace('1ff','200')])))==[
    'WORK end_ms=4097 interval_WS_submits=128 GMEM=256..263 SYSMEM=2296+ early_color=1 early_fetch=2 '
    'discard_clip=3 large_fb_one=4 large_fb_tiled=5 large_FP16_fb_GMEM=6 large_FP16_GMEM=7 large_fb_barrier=8']
assert list(pipeline([(1,dict(perf_mark=cost))]))[0].endswith('WS_cost_samples=27')
assert not list(pipeline([(1,dict(perf_mark=cost[:-1]+'c'))]))
health=[(18,31,0x6900),(18,31,0x6900),(17,32,0x6b01),(18,33,0x6b01),(18,0,0x6b00)]
assert list(pipeline([(1,dict(health=[row])) for row in health]))==[
    'WS_SUBMIT ms=31 worker_queued_at_least=1','WS_FENCE ms=33 observed=retained_surface']
for count in (1,64,512):
    assert list(pipeline(capture([f'MARK DPU DRAWABLE 101 {count}'])))==[
        f'CLIENT_PRESENT pid=101 scheduled_at_least={count}']
for bad in ('0 1','31 0','1 32','-2 64','123 512 extra'):
    assert not list(pipeline(capture(['MARK DPU DRAWABLE '+bad])))
pipe='MARK GMU PIPE f=407 ws=2/1 client=12/13'
room='MARK GMU ROOM ws=1 calls=512 busy=99 try=19 back=11'
chain='MARK GMU CHAIN 200 1/2/1/2/4/1/6'
proof='MARK GMU MAP 800 3/4/3230/11'
ubwc='MARK DPU UBWC 123 200/0/2/ff'
assert list(pipeline(capture([ubwc,ubwc+'fffffff',ubwc+'/0'])))==[
    'UBWC ms=291 WS_private_no_view=512 WS_private_with_view=0 other_mapped=2 WS_gpu_resets=255']
assert list(pipeline(capture([ubwc+'/10/ff',ubwc+'/1/2/3',ubwc+'/1/100000000'])))==[
    'UBWC ms=291 WS_private_no_view=512 WS_private_with_view=0 other_mapped=2 WS_gpu_resets=255 '
    'WS_same_layout_resize=16 WS_layout_change=255']
assert list(pipeline([(1,dict(perf_mark=proof))]))==[
    'MAP client_marker=2048 reused=3 walked=4 avoided_pages=12848 scanout_reused=17']
assert next(pipeline([(1,dict(perf_mark=proof+' i3'))])).endswith(' live_mapping_hits=3')
for bad in (proof[:-3],proof.replace('800','801'),proof.replace('3230','ffff'),proof+'/0',proof+' i4'):
    assert not list(pipeline([(1,dict(perf_mark=bad))]))
line,=pipeline([(1,dict(perf_mark=chain))])
assert 'WS_calls=512 fallback=11' in line and 'conflict=4' in line and 'issued_after_private_growth=6' in line
assert next(pipeline([(1,dict(perf_mark=chain+'/1a'))]))==line+' issued_disjoint_pages=26'
assert not list(pipeline([(1,dict(perf_mark=chain+'/1f0'))]))
for invalid in (chain+'0a',chain[:-2],chain.replace('200','201'),chain.replace('200','0')):
    assert not list(pipeline([(1,dict(perf_mark=invalid))]))
records=capture([one])+[(1,dict(perf_mark=pipe)),(2,dict(perf_mark=room))]
line,issued,admitted=pipeline(records)
assert 'prior_ready=30/200' in line and 'latches/s=50.00' in line
assert 'ws_depth3=1' in issued and 'client_depth3=13' in issued and 'fallback=11' in admitted
app=room.replace('ws=1','ws=0')
assert 'background=100 background_pending=17' in next(pipeline([(1,dict(perf_mark=app+' b64/11'))]))
for invalid in (room+' b0/0',app+' b201/0',app+' b20/21',app+' b200/10'):
    assert not list(pipeline([(1,dict(perf_mark=invalid))]))
for msg in (pipe[:-1]+'?',pipe.replace('407','8'),room[:-2]+'28',room.replace('512','32')):
    assert not list(pipeline([(1,dict(perf_mark=msg))]))
path='MARK GMU PATH 200 14 38 18c c8 28 100 f0'
assert list(pipeline([(1,dict(perf_mark=path))]))==[
    'CLIENT jobs=512 invalid=20 empty=56 global_mixed=396 local_clear=200 private_only=40 eligible=256 deferred=240']
for msg in (path[:-3],path.replace('200','201'),path.replace('18c','1'),path.replace('f0','101'),
            path.replace('28','39'),path.replace('28','zz'),path.replace('c8','123')):
    assert not list(pipeline([(1,dict(perf_mark=msg))]))
cpu='MARK EDGE CPU ms=14500 ws=11/12 client=13/14'
def edge_capture(count=42):
    def dvfs(ms):return f'MARK DVFS ms={ms} n=42 bg=2 qos=35 cut=1 off=0 pk=510'
    events=[dvfs(4500),one,two,window(13000,100),dvfs(14500),
            f'MARK DAILY EDGE 32 7 {count}',cpu,cpu,'MARK GMU QUIET entered']
    rows=capture(events)
    for _,p in rows:
        if not p['display_mark'].startswith('MARK DPU '):
            p['perf_mark']=p.pop('display_mark')
    return rows
edge=script['edge_windows']
placement,f1,f2,quiet=list(edge(edge_capture()))
assert 'ms=4500..14500 WS_E/P=11/12 client_E/P=13/14' in placement
assert 'active_samples=32/42 prefer=1 busy=1 avoid_spill=1' in placement
assert 'latches/s=50.00' in f1 and 'latches/s=100.00' in f2 and quiet=='GMU QUIET entered'
assert 'active_samples' not in next(edge(edge_capture(43)))
assert 'ms=?..14500' in next(edge(edge_capture()[1:]))
rows=edge_capture()
del rows[5]
assert list(edge(rows))==['EDGE ms=?..14500 WS_E/P=11/12 client_E/P=13/14','GMU QUIET entered']
for bad in ('ms=14501 ws=1/2 client=1/1','ms=14500 ws=4294967296/0 client=0/0',
            'ms=14500 ws=0/0 client=0/0'):
    rows=edge_capture()[:7]
    rows[-1][1]['perf_mark']='MARK EDGE CPU '+bad
    assert not list(edge(rows))
jitter=one+' j37/10/14c08'
assert script['flow_window'](jitter)==script['flow_window'](one)
assert script['frame_tail'](jitter)==' ge20ms=55 gt_two_60Hz_periods=16 longest_ms=85.000'
assert script['flow_window'](jitter+' dc1')==script['flow_window'](one)
assert script['frame_tail'](jitter+' dc1').endswith(' direct=193 A2D=7')
assert script['flow_window'](jitter+' dc1/c8')
assert not script['flow_window'](jitter+' dc1/c9')
assert script['frame_tail'](jitter+' dc1/07').endswith(' direct=193 A2D=7 BGRA8=7 RGBA16F=193')
short=jitter+' dc1/07 s48/17'
assert script['flow_window'](short)==script['flow_window'](one)
assert script['frame_tail'](short).endswith(' le10ms=72/200 longest_le10ms_run=23')
def pacing(*messages):
    return list(script['frame_intervals'](capture(messages),pacing=True))

# 300 jobs at 2 ms each across 200 actual latches. Dropped LOAD/ASYNC
# packets do not affect endpoints, but incomplete GPU coverage is unknown.
timing='MARK DPU RUN 1388 2328 c8 12c/12c 0/9600/0 0/0 0/0 12c/9600 4b00'
row,summary=pacing(short,short,timing,timing)
assert 'le10ms=72/200 best_run=23 ge20ms=55 ge50ms=1 worst_ms=85.000 direct=193/200' in row
assert row.endswith('WS_us/latch~3000 WS_us/job~2000 jobs=300')
assert summary.endswith('windows_ge100=0 excluded=0')
for extra in ([],[timing.replace('12c/12c','12d/12c')],[timing[:-4]+'1000'],
              [timing,timing.replace('0/9600/0','0/9700/0')]):
    assert pacing(short,*extra)[0].endswith('WS_us/latch=unknown')
for inputs in ([timing],[short,short.replace('s48/17','s47/17')],
               [short,timing.replace('2328 c8','2328 c9')],
               [short,timing.replace('1388 2328','1389 2329')]):
    excluded,=pacing(*inputs)
    assert excluded.startswith('COVERAGE windows=0 ')
for suffix in (' s1/2',' s92/4',' s91/1',' s1/0',' s0/1',' s1/'):
    assert not script['flow_window'](jitter+' dc1/07'+suffix)
for suffix in (' dbd',' dc8',' dc9',' d',' d0 d1'):
    assert not script['flow_window'](jitter+suffix)
for suffix in (' j37/0/14c08',' j37/38/14c08',' j37/10/7800',' j37/10/90000',' j37/10/'):
    assert not script['flow_window'](one+suffix)
joined,=budgets(capture([one,stamp(8000),two]))
assert 'windows=2 n=600 latches/s=75.00' in joined and 'frame_us=13333.3 budget_us=8333.3' in joined
assert 'to_validation=3333.3 to_source_start=2000.0 source_to_program=3000.0 latch=5000.0' in joined
assert 'ready_pct=10.0 intervals_ge50ms=2' in joined
for bad in (window(5000,500),window(5000,400,60),one+' 1',one+'f00',one.replace(' 7d0 ',' 7d1f ')):
    assert not list(budgets(capture([bad])))
for rows in (capture([one,'MARK DPU START 1 2 3',two]),capture([one,one+'x',two]),
             capture([one,stamp(8000),two])[::2],capture([one,window(9000,200,60)]),
             capture([one,window(9001,200)]),capture([one])+[(1,None)]+capture([two])):
    first,second=budgets(rows)
    assert all('windows=1' in row for row in (first,second))
pace=['MARK DPU PACE 3e8 3 7 1','MARK DPU PACE 1388 5 e 2']
assert 'short=2 regular=7 long=1' in next(phases(capture(pace)))
for bad in ('MARK DPU PACE x','MARK DPU START 3 1 1'):
    assert not list(phases(capture([pace[0],bad,pace[1]])))
assert not list(phases(capture([pace[0],stamp(1234),pace[1]])[::2]))
assert not list(phases(capture(pace[::-1])))
slip='MARK DPU SLIP 3e8 a 8c 3 1'
assert list(phases(capture([pace[0],slip,slip])))==[
    'SLIP ms=1000 samples=10 timer_late_ewma_us=140 adjusted=3 late_over_2ms=1']
for bad in (slip+' 0',slip.replace('3e8','3e7'),slip.replace('8c','7d1'),
            slip.replace(' a ',' b '),slip.replace(' 3 ',' c ')):
    assert not list(phases(capture([pace[0],bad])))
assert not list(phases(capture([pace[0],stamp(1243),slip])[::2]))
# Maintenance attribution records only decode against the preceding FLOW window.
flow=window(5040,100)
obs3='MARK DPU OBS3 13b0 2350 64 0 c 9 12c c8 50 32'
obs3r='MARK DPU OBS3R 13b0 2350 64 0 1 2 0 0 0 3 1 0 4'
obs1='MARK DPU OBS3 13b0 2350 64 1 7 6 3c 37 14 12'
kind='MARK DPU KIND 13b0 2350 64 b 16 21 2c 37 42 4d'
walk='MARK DPU WALK 13b0 2350 64 2 5 9 3 7'
out=list(phases(capture([flow,obs3,obs3r,obs1,kind,walk])))
assert len(out)==6 and 'FLOW ms=5040..9040 n=100' in out[0]
assert 'OBS3 ms=5040..9040 n=100 client=all submissions=12 complete_manifests=9' in out[1]
assert 'submit_kib=300 scoped_submit_kib=200 complete_kib=80 scoped_complete_kib=50' in out[1]
assert 'client=all fallback_counts no_manifest=1 unbound=2' in out[2]
assert all(t in out[2] for t in ('trunc=3','alias=1','wire7=0','invalid_handle=4'))
assert 'client=ws submissions=7 complete_manifests=6 submit_kib=60 scoped_submit_kib=55' in out[3]
assert 'cleaned_kib driver=11 wc=22 cached=33 kernel=44 import_ro=55 import_rw=66 import_nc=77' in out[4]
assert 'submissions=2 visited=5 held=9 completions=3 comp_visited=7' in out[5]
for broken in (obs3.replace(' 13b0 ',' 13b1 '),obs3.replace(' 64 0 ',' 64 2 '),
               obs3.replace(' 0 c 9 ',' 0 8 9 '),obs3.split(' 0 c 9 ')[0]+' 0 c 9 ffffffff',
               obs1.replace(' 1 7 6 ',' 1 7 8 ')):
    assert len(list(phases(capture([flow,broken]))))==1
for attr in (obs3,obs3r,obs1,kind,walk):
    assert len(list(phases(capture([attr]))))==0
print('Panel cadence FIFO timing, loss, TE histogram, weighted windows, timer pacing and overlap guards OK')
