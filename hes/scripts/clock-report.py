"""Compare hardware, Mach and calendar clocks against bounded host read times."""
import argparse
import json
from pathlib import Path


def sample(row):
    """An FF packet can arrive anywhere within one complete EP0 batch."""
    if (not isinstance(row, dict) or row.get('continuous') is not True or
            row.get('rc') != 0 or row.get('invalid') or not isinstance(row.get('ep0'), list)):
        return
    entry, start, end = (row.get(k) for k in ('entry', 'read_start_ns', 'read_end_ns'))
    if not all(type(n) is int and n >= 0 for n in (entry, start, end)) or not 0 < end-start <= 12*10**9:
        return
    found = [p for p in row['ep0'] if isinstance(p, dict) and 'clock_hz' in p]
    if len(found) != 1:
        return
    p = found[0]
    for k in ('seq', 'tick', 'clock_hz', 'raw_ticks', 'mach_ticks', 'mach_ms', 'calendar_ms'):
        bits = 64 if k in ('raw_ticks', 'mach_ticks') else 32
        if type(p.get(k)) is not int or not 0 <= p[k] < 1 << bits:
            return
    if p['seq'] & 127 == 15 and p['clock_hz']:
        return entry, start, end, p


def runs(rows):
    # Endpoint clocks are cumulative. Missing intermediate USB batches do not
    # narrow the host interval. Never splice resets or different enumerations.
    run = []
    for row in rows:
        if not isinstance(row, dict) or 'devices' in row or (run and row.get('entry') != run[-1][0]):
            if run:
                yield run
                run = []
        current = sample(row)
        if current is None:
            continue
        entry, start, end, p = current
        if run:
            _, _, previous_end, old = run[-1]
            if (start < previous_end or end-run[0][1] > 3600*10**9 or p['clock_hz'] != old['clock_hz']
                    or any(p[k] <= old[k] for k in ('seq', 'tick', 'raw_ticks', 'mach_ticks'))):
                yield run
                run = []
        run.append(current)
    if run:
        yield run


def elapsed_ms(first, last):
    # Milliseconds are sent modulo 2^32. Preserve backward calendar jumps.
    return ((last-first + (1 << 31)) % (1 << 32) - (1 << 31)) / 1000


def report(rows):
    seen = False
    for run in runs(rows):
        seen = True
        entry, start, end, a = run[0]
        _, later, finish, b = run[-1]
        low, high = (later-end)/1e9, (finish-start)/1e9
        prefix = f"USB {entry} FF n={len(run)}"
        if low < 30:
            yield prefix + ' insufficient host interval (<30s)'
            continue
        raw = (b['raw_ticks']-a['raw_ticks'])/a['clock_hz']
        mach = elapsed_ms(a['mach_ms'], b['mach_ms'])
        calendar = elapsed_ms(a['calendar_ms'], b['calendar_ms'])
        mhz = (b['mach_ticks']-a['mach_ticks'])/raw/1e6
        yield (f"{prefix} seq={a['seq']}..{b['seq']} host={low:.3f}..{high:.3f}s "
               f"raw={raw:.3f}s mach={mach:.3f}s calendar={calendar:.3f}s "
               f"mach_ticks/raw_s={mhz:.4f}MHz")
        # A calendar adjustment can mimic a rate change. Show intermediate
        # intervals so a discrete step is visible even when endpoints agree.
        for left, right in zip(run, run[1:]):
            p, q = left[3], right[3]
            delta = elapsed_ms(p['calendar_ms'], q['calendar_ms']) - elapsed_ms(p['mach_ms'], q['mach_ms'])
            if abs(delta) >= 0.1:
                yield f"  seq={p['seq']}..{q['seq']} calendar-minus-mach={delta:+.3f}s"
    if not seen:
        yield 'FF clock samples unavailable'


def records(path):
    with path.open() as stream:
        for line in stream:
            try:
                yield json.loads(line)
            except ValueError:
                yield None


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('captures', type=Path, nargs='+')
    for path in parser.parse_args().captures:
        print(path)
        print(*report(records(path/'raw.jsonl' if path.is_dir() else path)), sep='\n')
