from pathlib import Path
from runpy import run_path

script = run_path(str(Path(__file__).with_name('present-phases.py')))
report, periods = script['report'], script['periods']


def sample(n, base=100000):
    ms = base+n*5000
    seq = n*128
    # Deliberately offset host receipt and device times.
    t = 120+n*4
    return [(t, dict(seq=seq+15, clock_hz=19200000, mach_ms=ms, raw_ticks=ms*19200)),
            (t+1, dict(seq=seq+36, hid_paired=1, contact_frames=90*n, hid_up=n, hid_errors=0)),
            (t+2, dict(seq=seq+52, present_attempts=32*n, deferred=8*n, lock_busy=7*n,
                       writer_pending=0, copy_changed=6*n)),
            (t+3, dict(seq=seq+142, dpu_latches=24*n, dpu_lost=0, dpu_boot_returns=0, sync_software=0))]


def capture(base=100000):
    return sample(0,base)+sample(1,base)+sample(2,base)[:1]


line, = report(capture())
assert 'attempts=32 deferred=8 share=25.00% lock_busy=7' in line
assert 'after_copy=6 latches=24' in line and 'contact_frames=90' in line
for i in range(9):
    rows = capture()
    assert not list(report(rows[:i]+[(0,None)]+rows[i+1:]))
    assert not list(report(rows[:i]+rows[i+1:]))
for i,key,value in [(0,'clock_hz',0), (4,'raw_ticks',-1), (8,'mach_ms',110010),
                    (5,'hid_paired',0), (6,'deferred',33), (6,'lock_busy',9),
                    (6,'copy_changed',None), (6,'seq',53), (7,'dpu_latches',True),
                    (3,'dpu_latches',40)]:
    rows = capture()
    rows[i][1][key] = value
    assert not list(report(rows))
assert not list(report(capture(170000)))  # exactly at 180 s
assert not list(report(capture(175000)))
combined = capture()+[(0,None)]+capture(185000)
assert [p for p,_ in periods(combined,180)] == [0,1]
assert 'intervals=2' in next(report(capture()+sample(2)[1:]+sample(3)[:1]))
print('Presenter phases: pairings, offset clocks, gaps, resets, overlapping reasons and boundaries OK')
