from pathlib import Path
import runpy
module=runpy.run_path(str(Path(__file__).with_name('check-panel-rate.py')))
runs,assess=module['runs'],module['assess']
def row(key, body):
    return f'{key} tick=123 #critical-23 MARK DPU {body}'
def success(events):
    return '均为 120 Hz' in assess(events)
seq=['HERTZ 3c 0 0','DCSSEQ f f 0','RATECHECK 3c 78 78','RATE 78 0 0','START 3 1 1']
ok=runs(row(1,b) for b in seq)['1']
assert success(ok)
for i in range(len(seq)):
    assert not success(ok[:i]+ok[i+1:])
    assert not success(ok[:i]+[ok[i]]+ok[i:])
for k in ('TE_FAIL','TIMER','LOST'):
    assert not success(ok+[(k,0,0,0)])
assert not any(success(e) for e in runs(row(1 if i<3 else 2,b) for i,b in enumerate(seq)).values())
assert '恢复后实测' in assess(ok[:2]+[('DCSSEQ',13,13,0),('RATEBACK',1,60,15),('RATE',60,0,0),ok[-1]])
assert '未确认' in assess([('RATEBACK',0,0,1),('RATE',60,0,0),ok[-1]])
unchanged=ok[:2]+[('RATECHECK',60,60,60),('DCSSEQ',13,0,5),('RATEBACK',0,0,15),('RATE',60,0,0),ok[-1]]
assert '两轮实测均为 60 Hz' in assess(unchanged) and '未再测量' in assess(unchanged)
assert '两轮实测均为' not in assess(unchanged[1:])
print('Panel rate: detection, missing and duplicate records, split boots, fallback and sync loss OK')
