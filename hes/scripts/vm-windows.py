"""Compare VM4K readings on the device clock, separately for each USB session."""
import argparse
from collections import defaultdict
from pathlib import Path
import re
from runpy import run_path
from statistics import median


read = run_path(str(Path(__file__).with_name('desktop-watchdog.py')))['read']
STAMP = re.compile(r'MARK VM4K ms=(\d{1,10}) free=(\d{1,8}) goal=(\d{1,8}) '
                   r'avail=(\d{1,8}) wire=(\d{1,8}) comp=(\d{1,8})')


def windows(rows, seconds):
    """No interpolation. The guest emits extra samples when free falls below reserve."""
    period = seconds * 1000
    buckets = defaultdict(list)
    prior = -1
    for _, packet in rows:
        if not packet:
            continue
        hit = STAMP.fullmatch(packet.get('display_mark', ''))
        if not hit:
            continue
        ms, free, goal, avail, wire, comp = map(int, hit.groups())
        if ms >= 2**32 or not goal or max(free, goal, avail, wire, comp) > 16 * 262144:
            continue
        if ms < prior:
            raise ValueError('VM clock went backwards within one USB entry')
        prior = ms
        buckets[ms // period].append((ms, free, goal, avail, wire, comp))
    for key, group in sorted(buckets.items()):
        # Keep the minimum in each occupied second so a low-memory burst
        # producing eight records per second cannot outweigh eight quiet seconds.
        by_second = {}
        for ms, free, *_ in group:
            second = ms // 1000
            by_second[second] = min(free, by_second.get(second, free))
        stamps, frees, _, available, wired, compressed = zip(*group)
        low = {t // 1000 for t, f, g, *_ in group if f < g}
        yield (f'window_s={key*seconds}..{(key+1)*seconds} samples={len(group)} '
               f'observed_s={len(by_second)} below_goal_s={len(low)} '
               f'first_ms={stamps[0]} last_ms={stamps[-1]} '
               f'free_min_MiB={min(frees)/256:.2f} free_median_min_MiB={median(by_second.values())/256:.2f} '
               f'avail_min_MiB={min(available)/256:.2f} wired_max_MiB={max(wired)/256:.2f} '
               f'compressor_max_MiB={max(compressed)/256:.2f}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('captures', nargs='+', type=Path)
    parser.add_argument('--seconds', type=int, default=60)
    args = parser.parse_args()
    if not 1 <= args.seconds <= 86400:
        parser.error('window must be between 1 and 86400 seconds')
    print('VM4K device uptime in half-open intervals. Omit startup samples with goal=0.')
    print('Counts of distinct observed seconds, not durations. Median of per-second free minima.')
    print('Available is the memorystatus estimate. Minima and maxima need not coincide.')
    for path in args.captures:
        for entry, rows in read(path).items():
            print(path.name, 'USB', entry)
            print(*windows(rows, args.seconds), sep='\n')
