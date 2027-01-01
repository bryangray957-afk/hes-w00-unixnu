from pathlib import Path
from runpy import run_path

windows = run_path(str(Path(__file__).with_name('vm-windows.py')))['windows']


def vm(ms, free, goal=256):
    return (0, {'display_mark': f'MARK VM4K ms={ms} free={free} goal={goal} avail=2048 wire=512 comp=128'})


# Extra samples and an EP0 gap must not create extra seconds, fill a missing
# interval, or blend in a new registry entry. The host clock is irrelevant.
rows = [vm(100, 1, 0), vm(1000, 512), vm(1100, 64), vm(1100, 32),
        (0, None), vm(59999, 768), vm(60000, 256), vm(61000, 4194305)]
first, last = windows(rows, 60)
assert 'window_s=0..60 samples=4 observed_s=2 below_goal_s=1' in first
assert 'free_min_MiB=0.12 free_median_min_MiB=1.56' in first
assert 'avail_min_MiB=8.00 wired_max_MiB=2.00 compressor_max_MiB=0.50' in first
assert 'window_s=60..120 samples=1 observed_s=1 below_goal_s=0' in last
assert not list(windows([(0, {}), (0, None), vm(2**32, 512)], 60))
try:
    list(windows([vm(5000, 512), vm(1, 512)], 60))
except ValueError:
    pass
else:
    raise AssertionError('clock regression accepted')
print('VM windows: device time, low-memory bursts, gaps, boundaries and invalid counters OK')
