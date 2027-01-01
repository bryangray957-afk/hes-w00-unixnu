from pathlib import Path
from runpy import run_path
import json
import tempfile

code = run_path(str(Path(__file__).with_name('touch-response.py')))
samples, sparse = code['samples'], code['sparse']
comparison = code['comparison']
assert list(code['holds']([(0,None)]+[(1,dict(input_mark='MARK THP HOLD '+item))
            for item in ('8000 1120 1120 0','750 99 2 90','749 3 0 0','5000 10 11 0',
                         '8000 0 0 0','8000 10 0','8000 10 0 4294967296',
                         '8000 1100 1020 80 t7350','8000 100 20 80 t8001')]))==[
    'SINGLE ms=8000 scans=1120 held=1120 moves=0 moves/s=0.00',
    'SINGLE ms=750 scans=99 held=2 moves=90 moves/s=120.00',
    'SINGLE ms=8000 scans=1100 held=1020 moves=80 moves/s=10.00 quiet_tail_ms=7350']

assert list(code['holds']([(i,dict(input_mark='MARK THP HOLD 800 100 10 70 t5 g'+s))
                          for i,s in enumerate(('34/1/12af','47/0/1','0/21/1','1/2','34/0/1x'))]))==[
    'SINGLE ms=800 scans=100 held=10 moves=70 moves/s=87.50 quiet_tail_ms=5 smooth_moves=52 big_after_25ms=1 release_ms=4783']

after=list(code['synchronized']([(1,dict(input_mark='MARK HIDWAIT 3000 3 2 10 5 55 a')),
                                 (2,dict(input_mark='MARK HIDWAIT 3001 3 3 11 0 80 0')),
                                 (3,dict(input_mark='MARK HIDWAIT 3002 1 2 10 5 55 a'))]))
assert len(after)==2 and 'POST_RELEASE' in after[0] and '"Dock"' in after[0] and '"Safari"' in after[1]

def direct_rows(*messages):
    return [(i,dict(critical_id=i,display_mark=msg)) for i,msg in enumerate(messages)]

def direct_report(rows, start=1000, end=5000):
    return list(code['direct_during'](rows,start,end))

points=direct_rows('MARK DPU PASS 3e8 80 3d 3c 1 2f','MARK DPU MISS 3e8 1 0 0 0 0 0 0 40 2',
                   'MARK DPU REJOIN 88 3d 1',
                   'MARK DPU PASS 1388 100 bd bc 1 af','MARK DPU MISS 1388 1 0 0 0 0 0 0 40 2')
assert direct_report(points)==['ACTIVE_DIRECT ms=1000..5000 attempts=128 queued=128 confirmed=128 evictions=0 direct_latches/s=32.00']
assert not direct_report(points,1001) and not direct_report(points,end=4999)
assert not direct_report(points[:2]+points[3:]) and not direct_report(points[:-1])
reset=direct_rows(*(p['display_mark'] if i!=2 else 'MARK DPU LOST 1 2 3' for i,p in points))
assert not direct_report(reset)
points[3][1]['display_mark']='MARK DPU PASS 1388 100 bd 3b 1 af'
assert not direct_report(points)

def window(admit=3, reset=False):
    for n in range(4):
        seq = n * 128
        path = dict.fromkeys(code['panel']['watch']['PATH'], 2)
        yield 5*n, dict(seq=seq+12, tick=seq+12, **path)
        if n < 3:
            yield 5*n+1, dict(seq=seq+43, tick=seq+43, hid_sample=n+1,
                              hid_status=0x209 if reset and n==1 else 0x109,
                              hid_attempts=n*admit, hid_drops=0, hid_notifications=n*admit,
                              hid_head=n*admit*16, hid_tail=n*admit*16)

active = list(comparison(list(window())))
assert 'valid_D7=1 with_admissions=1 with_admissions_and_head_changes=1' in active[0]
assert 'accepted=6 drops=0 nonempty_polls=0/3' in active[1] and 'head_changes=2' in active[2]
assert 'valid_D7=1 with_admissions=0' in next(comparison(list(window(0))))
assert 'valid_D7=0' in next(comparison(list(window(reset=True))))
assert 'windows=0' in next(comparison(list(window())[:3]+[(8, None)]+list(window())[4:]))


def mark(i, ms, ac, flips=7184, aux=None):
    a4 = ac if aux is None else aux
    cad = f'MARK DPU CAD {ms:x} {ac:x} {flips:x} 0 0 0 4 1111 {a4:x}'
    return (i, dict(critical_id=i, display_mark=cad))


a = mark(3, 1000000, 120000, 7183)
b = mark(5, 1060000, 127200)
mid = (4, dict(critical_id=4))
assert list(sparse([a, mid, b])) == [
    'SPARSE ms=1000000..1060000 gap_ms=60000 latches=7183..7184 INTF1_ac/s=120.00 INTF1_a4/s=120.00']
for bad in (None, (4, None), (4, dict(critical_id=4, display_mark='MARK DPU CAD broken')),
            (4, dict(critical_id=4, display_mark='MARK DPU START 1 2 3'))):
    assert not list(sparse([a] + ([] if bad is None else [bad]) + [b]))
for bad in (mark(5, 1100000, 132000), mark(5, 1030000, 123600), mark(5, 1060000, 127200, 7200),
            mark(5, 1060000, 127200, 7000), mark(5, 1060000, 110000),
            mark(5, 1060000, 127200, aux=0xffffffff), mark(5, 1060000, 127200, aux=4000)):
    assert not list(sparse([a, mid, bad]))
hid = 'MARK HIDACT 4e20 2a 3 30 ff ffffffff 0 1'
data = [(0, {'hid_activity_mark': x}) for x in
        (hid, hid[:-1]+'2', hid[:-2], hid.replace('4e20', '0'), hid+' 1')]
assert list(samples(data)) == [
    'HID ms=20000 active_reports=42 all_up=3 attempts=48 latches=255 idle_ms=n/a cursor_move_ms=0 event_driver=1']


def activity(i, **edits):
    fields = dict(ms=1000+3000*i, down=270*i, up=1, attempts=270*i+1,
                  flips=90*i, idle=0, move=0xffffffff, driver=1)
    fields.update(edits)
    line = 'MARK HIDACT ' + ' '.join(f'{x:x}' for x in fields.values())
    return i, dict(critical_id=i, hid_activity_mark=line)


short = code['touch_windows']
def active(i, record):
    return i, dict(critical_id=i, hid_activity_mark='MARK HIDACT '+record)
before = active(5, '2afa9 7 1 8 33d 138 ffffffff 1')
after = active(6, '2bb64 64 8 6c 41e 9b ffffffff 1')
assert list(short([before, after])) == [
    'TOUCH ms=176041..179044 reports=93 lifts=7 latches=225 latches/s=74.93']
assert not list(short([before, (0,None), after]))
assert not list(short([before, (7,dict(after[1],critical_id=7))]))
assert not list(short([activity(0),activity(1,attempts=0)]))
assert 'latches/s=0.00' in next(short([activity(0),activity(1,flips=0)]))
sustained = code['sustained']
stationary = code['stationary']
sync_mark='MARK HIDSYNC 1f40 1 7d0 24 65 0 0 19 20a'
irq='MARK HIDIRQ 1f40 1 129 2 2001 3 30d40'
assert list(code['synchronized']([(n,dict(input_mark=m)) for n,m in enumerate([
    irq,irq+' 0',irq.replace('129','3ec'),irq.replace('30d40','30d41'),irq.replace('30d40','80')])]))==[
    'HIDIRQ ms=8000 masked=1 last_spi=297 bounded_returns=2 last_id=8193 drains_over_128=3 peak=200000']
assert list(code['synchronized']([(n,dict(input_mark=m)) for n,m in enumerate([
    sync_mark,sync_mark+' 1',sync_mark.replace('20a','400'),sync_mark.replace(' 1 ',' 3 ')])]))==[
    'HIDSYNC ms=8000 phase=unchanged span_ms=2000 reports=36 latch=101 ws_submits=0 '
    'presents=0 ws_bsd_returns=25 busy_at_sample=submit_lock,fence,import']
frozen = [activity(i, ms=ms, down=d, up=u, attempts=d+u, flips=14935)
          for i,(ms,d,u) in enumerate(((1475917,5657,282),(1478921,5778,290),(1481924,5888,304)))]
press = 3,dict(critical_id=3,input_mark='MARK TAP flip=14936 submit_us=4485736 latch_us=6905')
cad = mark(4,1486244,170000,14936)
assert list(stationary(frozen+[press,cad])) == [
    'SAME_FRAME ms=1475917..1481924 span_ms=6007 intervals=2 max_interval_ms=3004 '
    'reports=253 down_move=231 up=22 attempts=253 latch=14935 next_flip=14936 '
    'submit_us=4485736 latch_us=6905 advanced_by_ms=1486244']
assert 'next_flip' not in next(stationary(frozen+[(3,None),press,cad]))
assert 'next_flip' not in next(stationary(frozen+[(3,dict(critical_id=3,input_mark='MARK TAP flip=14937 submit_us=1 latch_us=1')),cad]))
assert 'advanced_by' not in next(stationary(frozen+[press,mark(4,1000,1,14936)]))
assert 'span_ms=12012' in next(stationary([activity(0,flips=5),activity(1,ms=13012,flips=5)]))
assert not list(stationary([activity(0,flips=5),activity(1,down=1,attempts=2,flips=5)]))
for bad in [dict(driver=0),dict(ms=999),dict(ms=20000),dict(attempts=8),dict(down=0),
            dict(flips=0),dict(flips=4),dict(flips=6),dict(flips=0xffffffff)]:
    assert not list(stationary([activity(0,flips=5),activity(1,**dict({'flips':5},**bad))]))
for cut in [[],[(1,None)],[(1,dict(critical_id=1,display_mark='MARK DPU TOUCHGATE 1 1 1472'))],
            [(1,dict(critical_id=1,input_mark='MARK THP WAKE'))],
            [(1,dict(critical_id=1,hid_activity_mark='MARK HIDACT incomplete'))]]:
    assert not list(stationary(frozen[:1]+cut+frozen[2:]))
run = [activity(i) for i in range(4)]
first, last = list(sustained(run))[0]
assert first[:5] == (1000, 0, 1, 1, 0) and last[:5] == (10000, 810, 1, 811, 270)
assert not list(sustained(run[:-1]))
assert list(sustained(run[:2] + [(99, {'seq': 11})] + run[2:])) == [(first, last)]
assert len(list(sustained(run + [activity(4)]))) == 1
assert len(list(sustained(run + [(4, None)] + run))) == 2
for bad in [(2, None), (2, dict(critical_id=2, hid_activity_mark='MARK HIDACT broken')),
            (2, dict(critical_id=2, display_mark='MARK DPU START 1 2 3')),
            (2, dict(activity(2)[1], critical_id=200)),
            activity(2, driver=0), activity(2, ms=0), activity(2, ms=6700),
            activity(2, down=0), activity(2, up=2), activity(2, attempts=544),
            activity(2, flips=0), activity(2, flips=0xffffffff),
            activity(2, down=400, attempts=401), activity(2, down=800, attempts=801)]:
    assert not list(sustained(run[:2] + [bad] + run[3:])), bad
assert not list(sustained(run[:2] + run[3:]))

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    msg = hid.encode().ljust(96, b'\0')
    packets = [dict(seq=i, tick=400+i, event=0x3000000a, part=i,
                    chunk=msg[24*i:24*i+24].hex()) for i in range(4)]
    def decode(groups):
        rows = [json.dumps(dict(entry=101, unix_ns=12345678+i, ep0=g)) for i, g in enumerate(groups)]
        (root/'raw.jsonl').write_text('\n'.join(rows)+'\n')
        return list(samples(code['read'](root)[101]))
    assert decode([packets[:2], packets[2:]]) == list(samples(data))
    assert not decode([packets[:2], packets[3:]])
    assert not decode([packets[:2], [dict(p, seq=p['seq']+1) for p in packets[2:]]])
print('Sparse CAD timing, discontinuities, HID bounds and sustained contact windows OK')
