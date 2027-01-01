"""Compare presenter contention by device uptime, without using USB arrival times."""
import argparse
from collections import Counter
from pathlib import Path
from runpy import run_path

watch = run_path(str(Path(__file__).with_name('desktop-watchdog.py')))
# The three counters are sampled at different instants. Bracket each triplet
# between two FF clocks. Never attribute a particular deferral to a press.
GROUPS = {
    36: ('contact_frames', 'hid_up', 'hid_errors'),
    52: ('present_attempts', 'deferred', 'lock_busy', 'writer_pending', 'copy_changed'),
    14: ('dpu_latches', 'dpu_lost', 'dpu_boot_returns', 'sync_software'),
}


def periods(rows, seconds):
    if type(seconds) is not int or seconds <= 0:
        raise ValueError('positive device window required')
    start = previous = None
    slots = {}
    for _, packet in rows:
        if packet is None:
            start = previous = None
            slots.clear()
            continue
        seq = packet['seq']
        slot = seq % 128
        if slot in GROUPS and start is not None:
            keys = GROUPS[slot]
            values = watch['counters'](packet, keys)
            if (not values or slot in slots or (slot == 36 and packet.get('hid_paired') != 1)
                    or seq - start[0] != (slot - 15) % 128):
                start = previous = None
                slots.clear()
                continue
            slots[slot] = dict(zip(keys, values))
        if slot != 15:
            continue
        ms = packet.get('mach_ms')
        tick = packet.get('raw_ticks')
        if (type(ms) is not int or not 0 < ms <= 0xffffffff or
                type(tick) is not int or not 0 < tick < 2**64 or packet.get('clock_hz') != 19200000):
            start = previous = None
            slots.clear()
            continue
        phase = ms // (1000 * seconds)
        if (start and seq == start[0]+128 and slots.keys() == GROUPS.keys() and phase == start[3]
                and 0 < ms-start[1] <= 20000 and 0 < tick-start[2] <= 20*19200000
                and abs((ms-start[1])*19200 - (tick-start[2])) <= 2*19200):
            current = {k: v for group in slots.values() for k, v in group.items()}
            if previous:
                delta = {k: v-previous[k] for k, v in current.items()}
                if (min(delta.values()) >= 0 and delta['deferred'] <= delta['present_attempts']
                        and max(delta[k] for k in ('lock_busy','writer_pending','copy_changed'))
                        <= delta['deferred']):
                    yield phase, delta
            previous = current
        else:
            previous = None
        start = seq, ms, tick, phase
        slots.clear()


def report(rows, seconds=180):
    phases = {}
    for phase, delta in periods(rows, seconds):
        total = phases.setdefault(phase, Counter())
        total.update(delta)
        total['intervals'] += 1
    for phase, c in sorted(phases.items()):
        a, d = c['present_attempts'], c['deferred']
        pct = f'{100*d/a:.2f}%' if a else 'n/a'
        yield (f"uptime_s={phase*seconds}..{(phase+1)*seconds} intervals={c['intervals']} "
               f"attempts={a} deferred={d} share={pct} lock_busy={c['lock_busy']} "
               f"writer_pending={c['writer_pending']} after_copy={c['copy_changed']} "
               f"latches={c['dpu_latches']} lost={c['dpu_lost']} boot_returns={c['dpu_boot_returns']} "
               f"software={c['sync_software']} contact_frames={c['contact_frames']} "
               f"lifts={c['hid_up']} hid_errors={c['hid_errors']}")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('captures', type=Path, nargs='+')
    parser.add_argument('--seconds', type=int, default=180)
    args = parser.parse_args()
    print('Paired, contiguous FB/FC/FE windows inside FF boundaries only. Counters are offset.')
    print('Deferral reasons can overlap. After-copy includes unavailable verification and source changes.')
    for capture in args.captures:
        for entry, rows in watch['read'](capture).items():
            print(capture, 'USB', entry)
            print(*report(rows, args.seconds), sep='\n')
