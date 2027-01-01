"""Read one HES Settings layer's presentation times without changing device state.

Run while scrolling Android Settings, or pipe previously saved dumps for one
unchanged layer to --stdin. Each dump starts with its refresh period in ns.
Window limits mirror HesFrameFlow::confirm. This is per-layer cadence, not
the panel mode, and it need not include every compositor update.
"""
import argparse
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import time


def parse(lines):
    # AOSP frameworks/native/services/surfaceflinger/FrameTracker.cpp,
    # dumpStats: desired present, actual present, ready. Pending is INT64_MAX.
    period = None
    actual = set()
    for raw in lines:
        row = raw.split()
        if not row:
            continue
        if len(row) == 1 and row[0].isdigit():
            if period is not None:
                yield period, sorted(actual)
            period, actual = int(row[0]), set()
            if not 1_000_000 <= period <= 100_000_000:
                raise ValueError('invalid display period')
        elif period is not None and len(row) == 3 and all(re.fullmatch(r'-?\d+', v) for v in row):
            stamp = int(row[1])
            if 0 < stamp < (1 << 63) - 1:
                actual.add(stamp)
        else:
            raise ValueError('expected a SurfaceFlinger --latency dump for one layer')
    if period is None:
        raise ValueError('no SurfaceFlinger display period')
    yield period, sorted(actual)


def windows(dumps, live=False):
    prev = period = start = None
    gaps = []
    for index, (new_period, stamps) in enumerate(dumps):
        if not stamps:
            # An empty read breaks continuity, but the same timestamps can
            # reappear in the next ring. Never count old presentations twice.
            start = None
            gaps.clear()
            continue
        # Live mode uses the first ring only as a watermark. Do not include
        # old activity, or a fence still pending in the baseline, in the rate.
        if live and index == 0:
            prev, period = stamps[-1], new_period
            continue
        if prev is not None and (new_period != period or prev not in stamps):
            # No shared timestamp means possible ring rollover, a layer
            # restart or a missing dump. Never count across this boundary.
            start = None
            gaps.clear()
            if stamps[-1] < prev:
                raise ValueError('timestamps regressed, start a new capture')
        period = new_period
        for stamp in stamps:
            if prev is not None and stamp <= prev:
                continue
            if start is None or stamp - prev > 500_000_000:
                start = stamp
                gaps.clear()
            else:
                gaps.append(stamp - prev)
            prev = stamp
            elapsed = stamp - start
            if elapsed >= 4_000_000_000 and len(gaps) >= 8:
                yield start, stamp, period, tuple(gaps)
                start = stamp
                gaps.clear()


def capture(seconds, layer=None):
    adb = shutil.which('adb') or str(Path.home() / 'Downloads/platform-tools/adb')
    def run(*args):
        cmd = subprocess.run([adb, *args], capture_output=True, text=True, timeout=5)
        if cmd.returncode:
            raise ValueError('ADB read failed')
        return cmd.stdout.strip()

    devices = [line.split()[0] for line in run('devices').splitlines()
               if line.split()[1:] == ['device']]
    if len(devices) != 1:
        raise ValueError('expected one available Android device')
    def read(command):
        return run('-s', devices[0], 'shell', command)
    if read('getprop ro.product.model') != 'HES-W00':
        raise ValueError('expected HES-W00')
    layers = [s for s in read('dumpsys SurfaceFlinger --list').splitlines()
              if 'com.android.settings/' in s and not s.startswith(('ActivityRecord', 'InputSink'))]
    if layer is None:
        if len(layers) != 1:
            raise ValueError('select one Settings layer with --layer from dumpsys SurfaceFlinger --list')
        layer = layers[0]
    if layers.count(layer) != 1:
        raise ValueError('missing or ambiguous Settings layer')
    command = 'dumpsys SurfaceFlinger --latency ' + shlex.quote(layer)
    end = time.monotonic() + seconds
    while True:
        snapshot, = parse(read(command).splitlines())
        yield snapshot
        left = end - time.monotonic()
        if left <= 0:
            break
        time.sleep(min(0.25, left))


def main():
    args = argparse.ArgumentParser(description=__doc__)
    mode = args.add_mutually_exclusive_group(required=True)
    mode.add_argument('--stdin', action='store_true')
    mode.add_argument('--live', type=int, metavar='SECONDS')
    args.add_argument('--layer', help='exact Settings surface to read when more than one is visible')
    opts = args.parse_args()
    if opts.live is not None and not 5 <= opts.live <= 120:
        args.error('choose 5 to 120 seconds')
    if opts.stdin and opts.layer:
        args.error('--layer requires --live')
    dumps = parse(sys.stdin) if opts.stdin else capture(opts.live, opts.layer)
    total = elapsed = slow = 0
    for start, end, period, gaps in windows(dumps, not opts.stdin):
        n = len(gaps)
        count = sum(g >= 50_000_000 for g in gaps)
        print(f'ANDROID layer_ms={start//1000000}..{end//1000000} n={n} '
              f'presents/s={n*1e9/(end-start):.2f} period_ns={period} ge50ms={count} '
              f'p95_ms={sorted(gaps)[(95*n-1)//100]/1e6:.2f}', flush=True)
        total += n
        elapsed += end - start
        slow += count
    if not total:
        raise ValueError('no continuous four-second window, frame rate unknown')
    print(f'ANDROID matched_ms={elapsed//1000000} n={total} presents/s={total*1e9/elapsed:.2f} ge50ms={slow}')


if __name__ == '__main__':
    try:
        main()
    except (ValueError, OSError, subprocess.TimeoutExpired) as exc:
        sys.exit('Android read timed out' if isinstance(exc, subprocess.TimeoutExpired) else str(exc))
