from pathlib import Path
import runpy
api=runpy.run_path(str(Path(__file__).with_name('present-report.py')))
def row(t,n,entry=10):
    packets=[dict.fromkeys(keys,n) for keys in api['GROUPS'].values()]
    packets[1].update(head_retries=n,last_reason=129)
    return dict(entry=entry,unix_ns=t*10**9,ep0=packets)
data=[row(0,1),row(6,5),row(12,2),row(38,7),row(39,8,11)]
lines=list(api['report'](data))
assert 'FC n=2 span=6.0s' in lines[4] and 'peak=5 last_reason=0x81' in lines[4]
assert sum(s.startswith('FC n=1') for s in lines)==3
assert list(api['report']([]))==['No counter samples']
old=row(0,5)
del old['ep0'][1]
assert 'FC unavailable' in list(api['report']([old]))
assert 'goodix=unknown' in list(api['report']([old]))[-1]
assert not any('FE ' in s for s in api['report'](data))
display=[dict(entry=1,unix_ns=t*10**9,ep0=[dict.fromkeys(api['DPU_COUNTS'],n)])
         for t,n in enumerate((1,2,0))]
lines=list(api['report'](display))
assert 'FE n=2' in lines[-2] and 'dpu_latches=1->2' in lines[-2] and 'FE n=1' in lines[-1]
samples=[row(t,0) for t in range(5)]
for sample,stage in zip(samples,(1,4,4,7,0x89)):
    sample['ep0'][2]['goodix_stage']=stage
assert list(api['report'](samples))[-1].endswith('goodix=linked->wait-submit->reading->baseline/stopped')
samples[0]['ep0'][2]['goodix_stage']=0
assert list(api['report'](samples[:1]))[-1].endswith('goodix=off')
def fb(t,seq,tick,**extra):
    sample=row(t,t)
    sample['ep0']=[dict(sample['ep0'][2],seq=seq,tick=tick)]
    return dict(sample,**extra)
first=fb(0,36,100)
first['ep0'].extend(dict(seq=i,tick=100) for i in range(37,164))
last=fb(8,164,200)
assert 'FB n=2' in list(api['report']([first,last]))[-1]
missing=dict(first,ep0=[p for p in first['ep0'] if p['seq']!=80])
assert sum(s.startswith('FB n=1') for s in api['report']([missing,last]))==2
no_slot=dict(last,ep0=[dict(seq=i,tick=120) for i in range(164,292)]+fb(8,292,200)['ep0'])
assert sum(s.startswith('FB n=1') for s in api['report']([first,no_slot]))==2
for end in (fb(8,292,200),fb(8,164,100),fb(8,164,99),dict(last,continuous=False),
            dict(last,rc=4),dict(last,invalid=[[1,'CRC']])):
    assert sum(s.startswith('FB n=1') for s in api['report']([first,end]))==2
for gap in (None,dict(devices=[]),dict(entry=10,unix_ns=1,ep0=None),dict(last,ep0=[],continuous=False)):
    assert sum(s.startswith('FB n=1') for s in api['report']([first,gap,last]))==2
assert not any(s.startswith('DF ') for s in api['report']([first,last]))
first['ep0'][1].update(dict.fromkeys(api['TOUCH_PATH'],1))
last['ep0'].append(dict(seq=165,tick=201,**dict.fromkeys(api['TOUCH_PATH'],2)))
assert 'DF n=2 span=8.0s' in list(api['report']([first,last]))[-1]
last['ep0'][1]['touch_notify']=0
assert sum(s.startswith('DF n=1') for s in api['report']([first,last]))==2
print('Counter deltas, gaps, reset, USB isolation and missing FC passed')
