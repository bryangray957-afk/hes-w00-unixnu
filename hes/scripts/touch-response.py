"""Separate IOHIDSystem ages from long, sparse display intervals on the guest clock."""
from pathlib import Path
from runpy import run_path
import argparse
import re

panel = run_path(str(Path(__file__).with_name('panel-cadence.py')))
read = panel['watch']['read']
HID = re.compile('MARK HIDACT' + r' ([0-9a-f]{1,8})' * 8)
TAP = re.compile(r'MARK TAP flip=(\d{1,10}) submit_us=(\d{1,10}) latch_us=(\d{1,10})')
SYNC = re.compile('MARK HIDSYNC' + r' ([0-9a-f]{1,8})' * 9)
WAIT = re.compile('MARK HIDWAIT' + r' ([0-9a-f]{1,8})' * 7)
IRQ = re.compile('MARK HIDIRQ' + r' ([0-9a-f]{1,8})' * 7)
BUSY = ('queue', 'submit_lock', 'submit', 'fence', 'programmed', 'retry', 'alloc', 'free', 'map', 'import')
MISSING = 0xffffffff
HOLD = re.compile('MARK THP HOLD' + r' ([0-9]{1,10})' * 4 +
                  r'(?: t([0-9]{1,10})(?: g([0-9a-f]{1,8})/([0-9a-f]{1,8})/([0-9a-f]{1,8}))?)?')


def holds(rows):
    """One aggregate after release. The user identifies which interval was stationary."""
    for _,packet in rows:
        m=HOLD.fullmatch((packet or {}).get('input_mark',''))
        if not m:
            continue
        ms,scans,quiet,posted=map(int,m.groups()[:4])
        if ms<750 or not scans or quiet>scans or max(ms,scans,posted)>MISSING:
            continue
        if m[5] and int(m[5])>ms:continue
        suffix=f' quiet_tail_ms={int(m[5])}' if m[5] else ''
        if m[6] is not None:
            smooth,bursts,end=(int(m[i],16) for i in (6,7,8))
            if max(smooth,bursts)>posted or bursts*25>ms:continue
            suffix+=f' smooth_moves={smooth} big_after_25ms={bursts} release_ms={end}'
        yield (f'SINGLE ms={ms} scans={scans} held={quiet} moves={posted} '
               f'moves/s={1000*posted/ms:.2f}'+suffix)


def comparison(rows):
    """Separate quiet desktops from periods of continued HID queue activity."""
    periods = []
    total = 0
    for first, last, _ in panel['watch']['windows'](rows):
        total += 1
        data, _ = panel['watch']['stall_queue_stats'](rows[first:last+1])
        if data:
            periods.append(data)
    active = [d for d in periods if d['accepted']]
    yield (f'F9 unchanged >=10s windows={total} valid_D7={len(periods)} '
           f'with_admissions={len(active)} with_admissions_and_head_changes='
           f'{sum(d["head_changes"] > 0 for d in active)}')
    if periods:
        yield (f'D7 inside those windows: accepted={sum(d["accepted"] for d in periods)} '
               f'drops={sum(d["drops"] for d in periods)} nonempty_polls='
               f'{sum(d["nonempty"] for d in periods)}/{sum(d["samples"] for d in periods)}')
    for d in active:
        yield ('D7 USB-relative s={start:.3f}..{end:.3f} seq={first}..{last} '
               'accepted={accepted} head_changes={head_changes} drops={drops}').format(**d)


def samples(rows):
    # The ages are system-wide and can also change for a hardware mouse.
    # An unopened event system may report an idle time of zero.
    for _, packet in rows:
        if packet is None:
            continue
        m = HID.fullmatch(packet.get('hid_activity_mark', ''))
        if not m:
            continue
        ms, down, up, queued, flips, idle, move, driver = (int(w, 16) for w in m.groups())
        if not ms or driver > 1:
            continue
        def age(value):
            return str(value) if value != MISSING else 'n/a'
        yield (f'HID ms={ms} active_reports={down} all_up={up} attempts={queued} '
               f'latches={flips} idle_ms={age(idle)} cursor_move_ms={age(move)} event_driver={driver}')


def synchronized(rows):
    """One device-side snapshot, even if the corresponding USB sample is delayed."""
    for _, p in rows:
        wait = WAIT.fullmatch((p or {}).get('input_mark', ''))
        if wait:
            ms, phase, role, pid, hint, switches, age = (int(x,16) for x in wait.groups())
            if not ((phase == 1 and role <= 1) or (phase == 3 and 1 <= role <= 3)):
                continue
            if not 0 < pid < 0x80000000 or age > ms + 2500:
                continue
            name = ('WindowServer','System Settings','Dock','Safari')[role]
            label = 'HIDWAIT' if phase == 1 else 'POST_RELEASE'
            yield (f'{label} ms={ms} first_thread="{name}" pid={pid} last_block_hint=0x{hint:x} '
                   f'context_switches={switches} last_switch_out_age_ms={age}')
            continue
        irq = IRQ.fullmatch((p or {}).get('input_mark', ''))
        if irq:
            ms, masked, spi, budget, last, bursts, peak = (int(x,16) for x in irq.groups())
            if (masked and not 32 <= spi < 1004) or peak>200000 or (bursts and peak<=128):
                continue
            yield (f'HIDIRQ ms={ms} masked={masked} last_spi={spi} bounded_returns={budget} '
                   f'last_id={last} drains_over_128={bursts} peak={peak}')
            continue
        match = SYNC.fullmatch((p or {}).get('input_mark', ''))
        if not match:
            continue
        ms, phase, span, reports, latch, submits, presents, returns, flags = (int(x,16) for x in match.groups())
        if (phase not in (1,2) or not 1900 <= span < ms or reports < 10 or not latch
                or flags >> len(BUSY)):
            continue
        active = ','.join(name for i,name in enumerate(BUSY) if flags & (1<<i)) or 'none'
        yield (f'HIDSYNC ms={ms} phase={"unchanged" if phase == 1 else "advanced"} span_ms={span} '
               f'reports={reports} latch={latch} ws_submits={submits} presents={presents} '
               f'ws_bsd_returns={returns} busy_at_sample={active}')


def stationary(rows):
    """Bracket a constant latch count by successful HID reports on the guest clock.

    HIDACT skips quiet samples. Do not mistake elapsed time for uninterrupted
    motion, or splice together reports across a missing critical record.
    """
    start = last = prior = tap = None
    intervals = longest = 0

    def finish(recovery=None):
        if not intervals:
            return
        elapsed, dn, up, attempts = (b-a for a, b in zip(start[:4], last))
        if dn + up < 10:
            return
        line = (f'SAME_FRAME ms={start[0]}..{last[0]} span_ms={elapsed} intervals={intervals} '
                f'max_interval_ms={longest} reports={dn+up} down_move={dn} up={up} '
                f'attempts={attempts} latch={last[4]}')
        if tap:
            line += f' next_flip={tap[0]} submit_us={tap[1]} latch_us={tap[2]}'
        if recovery:
            line += f' advanced_by_ms={recovery}'
        yield line

    for _, packet in rows:
        if packet is not None and 'critical_id' not in packet:
            continue
        packet = packet or {}
        seq = packet.get('critical_id')
        aux, msg = packet.get('input_mark', ''), packet.get('display_mark', '')
        gap = (seq is None or prior is None or seq != prior+1 or
               msg.startswith(panel['RESTART'] + ('MARK DPU TOUCHGATE ',)) or aux.startswith('MARK THP WAKE'))
        prior = seq
        if gap:
            yield from finish()
            start = last = tap = None
            intervals = longest = 0
        if seq is None:
            continue
        if intervals and (m := TAP.fullmatch(aux)):
            point = tuple(map(int, m.groups()))
            if point[0] == last[4]+1 and max(point) < MISSING:
                tap = point
        if intervals and (m := panel['CAD'].fullmatch(msg)):
            ms, _, flips = (int(x, 16) for x in m.groups()[:3])
            if flips != last[4] or ms < last[0]:
                yield from finish(ms if 0 <= ms-last[0] <= 15000 and last[4] < flips < MISSING else None)
                start = last = tap = None
                intervals = longest = 0
        if 'hid_activity_mark' not in packet:
            continue
        m = HID.fullmatch(packet['hid_activity_mark'])
        point = tuple(int(x,16) for x in m.groups()) if m else None
        if point and (not point[0] or not point[4] or MISSING in point[:5] or point[7] != 1):
            point = None
        if last and point:
            dt, dn, up, n, flips = (b-a for a,b in zip(last,point[:5]))
            skew = (point[3]-point[1]-point[2]) - (start[3]-start[1]-start[2])
            if (2900 <= dt <= 15000 and min(dn,up,n,flips) >= 0 and n <= dt
                    and abs(n-dn-up) <= 2 and abs(skew) <= 2):
                if not flips and dn and n and not tap:
                    longest = max(longest, dt)
                    intervals += 1
                    last = point
                    continue
                if flips:
                    yield from finish(point[0])
                    intervals = 0
        yield from finish()
        start = last = point
        tap = None
        intervals = longest = 0
    yield from finish()


def hid_points(rows):
    """HID snapshots with a break on missing records and display restarts."""
    event = None
    for _, packet in rows:
        if packet is not None and 'critical_id' not in packet:
            continue
        packet = packet or {}
        seq = packet.get('critical_id')
        gap = (seq is None or event is None or seq != event+1 or
               packet.get('display_mark','').startswith(panel['RESTART']))
        event = seq
        if not gap and 'hid_activity_mark' not in packet:
            continue
        match = HID.fullmatch(packet.get('hid_activity_mark',''))
        point = tuple(int(x,16) for x in match.groups()) if match and seq is not None else None
        if point and (not point[0] or point[7] != 1):
            point = None
        yield gap, point


def touch_windows(rows):
    """Include lifts and freezes in short device-clock windows with input."""
    last = None
    for gap, point in hid_points(rows):
        if not gap and last and point:
            dt,dn,up,attempts,flips = (x-y for x,y in zip(point[:5],last))
            if (2900 <= dt <= 3200 and 0 < dn <= dt and 0 <= up <= dn+1
                    and abs(attempts-dn-up) <= 2 and 0 <= flips*1000 <= 120*dt+1000):
                yield (f'TOUCH ms={last[0]}..{point[0]} reports={dn} lifts={up} '
                       f'latches={flips} latches/s={1000*flips/dt:.2f}')
        last = point


def sustained(rows):
    """Find at least three continuous periods of steady input with no lift."""
    first = last = None
    for gap, point in hid_points(rows):
        if not gap and last and point:
            dt,dn,up,attempts,flips = (x-y for x,y in zip(point[:5],last))
            if (2900 <= dt <= 3200 and up == 0 and 60*dt <= dn*1000 <= 160*dt
                    and abs(attempts-dn) <= 2 and 0 <= flips <= dt):
                last = point
                continue
        if first and last[0]-first[0] >= 8700:
            yield first,last
        first = last = point
    if first and last[0]-first[0] >= 8700:
        yield first,last


def direct_during(rows,begin,end):
    """Report only matched counter snapshots strictly within one HID run."""
    first = last = prior = pair = None
    for _,p in rows:
        if p is not None and 'critical_id' not in p:
            continue
        seq = p.get('critical_id') if p else None
        msg = p.get('display_mark','') if p else ''
        if seq is None or prior is None or seq!=prior+1 or msg.startswith(panel['RESTART']):
            if first and last[0]<end:
                break
            pair=None
        prior=seq
        sample=panel['direct_sample'](pair,msg)
        hit=panel['PASS'].fullmatch(msg)
        pair=tuple(int(x,16) for x in hit.groups()) if hit and seq is not None else None
        if not sample or sample[0]<begin:
            continue
        if sample[0]>end:
            break
        if last and (sample[0]<last[0] or any(a<b for a,b in zip(sample,last))):
            return
        if not first:first=sample
        last=sample
    if first and last[0]>first[0] and last[1]>first[1]:
        dt,attempts,queued,confirmed,evicted,*_= (x-y for x,y in zip(last,first))
        if queued<=attempts and abs(queued-confirmed)<=1:
            yield (f'ACTIVE_DIRECT ms={first[0]}..{last[0]} attempts={attempts} queued={queued} '
                   f'confirmed={confirmed} evictions={evicted} direct_latches/s={1000*confirmed/dt:.2f}')


def sparse(rows):
    # Continue to exclude these from panel-cadence.py's interactive windows.
    # Two latches a minute may simply reflect an otherwise idle desktop.
    last = prior = None
    for _, packet in rows:
        if packet is None:
            last = prior = None
            continue
        if 'critical_id' not in packet:
            continue
        event = packet['critical_id']
        msg = packet.get('display_mark', '')
        if last is None or event != last + 1 or msg.startswith(panel['RESTART']):
            prior = None
        last = event
        if not msg.startswith('MARK DPU CAD'):
            continue
        high=msg.startswith('MARK DPU CAD165 ')
        m = panel['CAD'].fullmatch(msg.replace('CAD165 ','CAD ',1) if high else msg)
        if not m:
            prior = None
            continue
        point = tuple(int(w, 16) for w in m.groups())
        ms, ac, flips, _, _, _, slow, wait, a4 = point
        if not ms or not flips or MISSING in (ac, a4) or slow > flips or wait > ms:
            prior = None
            continue
        old, prior = prior, (point,high)
        if old is None or old[1]!=high:
            continue
        old=old[0]
        diff = tuple(x-y for x, y in zip(point, old))
        dt, n, count, _, _, _, late, cost, other = diff
        if (not 30000 < dt <= 90000 or min(diff) < 0 or not 1 <= count <= 3
                or not 0 < n <= dt or not 0 < other <= dt or late > count or cost > dt+1):
            continue
        yield (f'SPARSE ms={old[0]}..{ms} gap_ms={dt} latches={old[2]}..{flips} '
               f'INTF1_ac/s={1000*n/dt:.2f} INTF1_a4/s={1000*other/dt:.2f}')


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('directory', type=Path)
    for entry, rows in read(ap.parse_args().directory).items():
        print(f'USB {entry} device ms, system-wide ages only. No proof of application dispatch.')
        for line in comparison(rows):
            print(line)
        for line in holds(rows):
            print(line)
        for line in synchronized(rows):
            print(line)
        print('Equal latch samples may include quiet time. TAP times the latest press to programming and latch.')
        for line in stationary(rows):
            print(line)
        points = list(samples(rows))
        print(f'HID samples={len(points)}. Missing ages or zero idle do not establish cursor activity.')
        for point in points:
            print(point)
        for line in touch_windows(rows):
            print(line)
        for a,b in sustained(rows):
            dt,down,_,_,flips = (x-y for x,y in zip(b[:5],a))
            print(f'ACTIVE ms={a[0]}..{b[0]} reports={down} all_up_delta=0 '
                  f'latches={flips} latches/s={1000*flips/dt:.2f} '
                  'sampled 60..160 reports/s, confirm gesture and mode separately')
            for line in direct_during(rows,a[0],b[0]):
                print(line)
        print('Sparse CAD pairs can occur on an idle desktop. Compare HID/WS separately.')
        for line in sparse(rows):
            print(line)


if __name__ == '__main__':
    main()
