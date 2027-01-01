"""Compare host receive windows per USB entry. EXIT text can be delayed or lost."""
import argparse
from datetime import datetime, timezone
import json
from itertools import groupby
import re
from pathlib import Path
from runpy import run_path
from hes_dpu_counts import DPU_COUNTS
from hes_cq_wait import CQ_MODES, CQ_WAIT
from hes_s1_diag import S1_DIAG, S1_REVOKES
from hes_touch_stage import HID_QUEUE, TOUCH_LIVE, TOUCH_PATH, TOUCH_QUIET, TOUCH_STABILITY, queue_state, stage_name


event_text = run_path(str(Path(__file__).with_name('boot-events.py')))['event_text']
WATCHDOG = re.compile(r'EXIT ([1-9]\d{0,9}) ([^\r\n]{1,32}) status=\d{1,3} sig=9 ns=20 code=3e9')
PATH = ('ws_enter', 'ws_locked', 'ws_leave', 'ws_wait', 'ws_wait_done',
        'ws_handoff', 'ws_handoff_done')
TOUCH = ('contact_frames', 'hid_down', 'hid_up', 'hid_errors')
S1_COST = ('s1_wait_ms', 's1_install_ms', 's1_revoke_ms')
S1_PAGES = ('iova_pages', 'iova_releases')
PAGES = ('disk_pages', 'demand_pages')
GROUPS = {
    'Dock PID/calls': ('dock_pid', 'calls'),
    'other GPU': ('gpu_submissions',),
    'launchd': ('pid1_calls',),
    'present attempts/deferred': ('present_attempts', 'deferred'),
    'FB contact frames/HID down/up/errors': TOUCH,
    'FD WS PID/changes/BSD returns/exits': ('ws_pid', 'ws_pid_changes', 'ws_bsd_returns', 'ws_exits'),
    'FD system watchdog SIGKILL 0x3e9/other': ('watchdog_3e9', 'watchdog_other'),
    'FE sync calls/edges/software/programs/latches/boot returns/lost': DPU_COUNTS,
}
MAX_GAP = 20  # Same host-side cutoff as present-report.py, in seconds.


def counters(packet, fields):
    values = tuple(packet.get(k) for k in fields)
    if all(type(v) is int and 0 <= v <= 0xffffffff for v in values):
        return values


def read(directory, origins=None):
    """Use packet order even when two ticks coincide. None breaks a run."""
    sessions = {}
    parts = {}
    previous = None
    with (directory / 'raw.jsonl').open() as source:
        for line in source:
            try:
                row = json.loads(line)
            except ValueError:
                previous = None
                continue
            if not isinstance(row, dict) or 'devices' in row:
                previous = None
                continue
            if 'ep0' not in row:
                continue
            entry, now = row.get('entry'), row.get('unix_ns')
            if type(entry) is not int or type(now) is not int or not isinstance(row['ep0'], list):
                previous = None
                continue
            bad = row.get('invalid') or row.get('rc') or row.get('continuous') is False
            if bad:
                previous = None
            for packet in row['ep0']:
                if not isinstance(packet, dict) or not counters(packet, ('seq', 'tick')):
                    previous = None
                    continue
                if 'event' in packet and (
                        not counters(packet, ('event', 'part')) or packet['part'] > 3
                        or not isinstance(packet.get('chunk'), str)
                        or not re.fullmatch('[0-9a-fA-F]{48}', packet['chunk'])):
                    previous = None
                    continue
                start, rows = sessions.setdefault(entry, (now, []))
                if origins is not None:
                    origins[entry] = start
                t = (now - start) / 1e9
                if rows and t < rows[-1][0]:
                    raise ValueError(f'{directory} USB {entry}: host clock moved backwards')
                if (previous != entry or not rows or packet['seq'] != rows[-1][1]['seq'] + 1
                        or packet['tick'] < rows[-1][1]['tick'] or t - rows[-1][0] > MAX_GAP):
                    parts.clear()
                    if rows:
                        rows.append((t, None))
                previous = entry
                if 'event' in packet:
                    message = event_text(parts, entry, packet)
                    if message and packet['event'] >> 28 == 1:
                        if message.startswith(('MARK DPU CA ', 'MARK DPU CAHZ ', 'MARK DPU CLICK ', 'MARK DPU PATH ',
                                               'MARK DPU TASK ', 'MARK DPU DRAG ', 'MARK DPU WAITS ', 'MARK DPU WK31 ',
                                               'MARK DPU UBWC ')):
                            packet['frame_id'] = packet['event'] & 0x0fffffff
                            packet['display_mark'] = message
                        elif message.startswith(('MARK GMU CHAIN ', 'MARK GMU STEP ', 'MARK GMU ROOM ws=1 ', 'MARK GUI exec ')):
                            packet['frame_id'] = packet['event'] & 0x0fffffff
                        elif not message.startswith(('MARK METER2 ', 'MARK ROOT READ ', 'MARK ROOT DMA ', 'MARK ROOT BATCH ', 'MARK ROOT RATE ', 'MARK ROOT IO ', 'MARK ROOT SNOOP ', 'MARK DAILY POWER ')):
                            message = None
                    if message and packet['event'] >> 28 == 3:
                        packet['critical_id'] = packet['event'] & 0x0fffffff
                        if message.startswith(('MARK DPU ', 'MARK VM4K ', 'MARK ROWS ', 'MARK WAKE WS ')):
                            packet['display_mark'] = message
                        if message.startswith(('MARK TAP ', 'MARK THP WAKE', 'MARK THP HOLD ', 'MARK HIDSYNC ', 'MARK HIDIRQ ', 'MARK HIDWAIT ')):
                            packet['input_mark'] = message
                    if message and (match := WATCHDOG.fullmatch(message)):
                        packet['watchdog_exit'] = match.groups()
                    if message and message.startswith(('MARK GUI exec ', 'MARK LAUNCH ',
                                                        'MARK EXECBOOST ', 'MARK VM4K ')):
                        packet['launch_mark'] = message
                    if message and message.startswith('MARK DAILY POWER '):
                        packet['power_mark'] = message
                    if message and message.startswith(('MARK ROOT READ ', 'MARK ROOT DMA ', 'MARK ROOT BATCH ', 'MARK ROOT RATE ', 'MARK ROOT IO ', 'MARK ROOT SNOOP ')):
                        packet['root_read_mark'] = message
                    if message and message.startswith(('MARK UFSMETER ','MARK METER2 ')):
                        packet['meter_mark'] = message
                    if message and message.startswith(('MARK OPP ', 'MARK DVFS ', 'MARK DAILY EDGE ', 'MARK MEMLAT ',
                                                        'MARK EDGE CPU ', 'MARK GMU QUIET ', 'MARK GMU DDR ', 'MARK GMU compute ', 'MARK GMU motion ', 'MARK GMU STEP ', 'MARK GMU 826 ', 'MARK WS METAL ',
                                                        'MARK GMU ROOM ', 'MARK GMU CHAIN ', 'MARK GMU PIPE ', 'MARK GMU PATH ', 'MARK GMU MAP ', 'MARK UFS READ ')):
                        packet['perf_mark'] = message
                    if message and message.startswith('MARK HIDACT '):
                        packet['hid_activity_mark'] = message
                rows.append((t, packet))
            if bad:
                previous = None
    return {entry: rows for entry, (_, rows) in sessions.items() if rows}


def counter_delta(a, b):
    if a is not None and b is not None and all(x <= y for x, y in zip(a, b)):
        return tuple(y-x for x, y in zip(a, b))


def queue_change(old, packet, t, start):
    # D7 comes from a separate sampler. Do not equate these timestamps
    # with FB, or subtract ring offsets as though they were event counts.
    if (queue_state(old) != 'ready' or queue_state(packet) != 'ready'
            or old['hid_status'] != packet['hid_status']
            or packet['hid_sample'] <= old['hid_sample']
            or packet['seq'] != old['seq'] + 128 or packet['tick'] <= old['tick']
            or not 0 < t-start <= MAX_GAP):
        return
    diff = counter_delta(counters(old, QUEUE_COUNTS), counters(packet, QUEUE_COUNTS))
    if diff and diff[0] >= diff[1]:
        return diff


QUEUE_COUNTS = ('hid_attempts', 'hid_drops', 'hid_notifications')


def interval_detail(label, keys, before, t, packet):
    """Each group has its own endpoints. Never assign a nearby I/O sample to a gesture."""
    start, old = before
    period = 32 if label == 'E2' else 128
    if (packet['seq'] != old['seq'] + period or packet['tick'] <= old['tick']
            or not 0 < t-start <= MAX_GAP):
        return ''
    if label == 'E1' and (packet['cq_hz'] != old['cq_hz'] or not packet['cq_hz']
                          or packet['cq_mode'] != old['cq_mode'] or packet['cq_mode'] not in CQ_MODES):
        return ''
    diff = counter_delta(counters(old, keys), counters(packet, keys))
    if not diff:
        return ''
    d = dict(zip(keys, diff))
    if label == 'D7':
        if not queue_change(old, packet, t, start):
            return ''
        # The offsets wrap. Equal observations do not prove that the head
        # never moved, and a notification is only an attempt to wake a reader.
        detail = ' '.join(f'delta_{k}={v}' for k, v in d.items())
        detail += (f" accepted={d['hid_attempts']-d['hid_drops']}"
                   f" head_changed={int(packet['hid_head'] != old['hid_head'])}"
                   f" tail_changed={int(packet['hid_tail'] != old['hid_tail'])}")
    elif label == 'E2':
        detail = f"physical_MiB={d['disk_pages']/256:.2f} demand_MiB={d['demand_pages']/256:.2f}"
    elif label == 'E0':
        detail = ' '.join(f'delta_{k}={v}' for k, v in d.items())
        calls = d['map_calls'] + d['release_calls']
        if calls:
            detail += (f" wait_mean_us={1000*d['lock_wait_ms']/calls:.2f}"
                       f" measured_stages_mean_us={sum(diff[3:])/calls:.2f}")
    elif label == 'E1':
        n = d['cq_timed']
        detail = f"delta_cq_timed={n} delta_cq_ge44={d['cq_ge44']} delta_cq_fallbacks={d['cq_fallbacks']}"
        if n:
            detail += (f" requested_mean_us={d['cq_requested_us']/n:.2f}"
                       f" elapsed_mean_us={d['cq_elapsed_us']/n:.2f}")
    else:
        detail = ' '.join(f'delta_{k}={v}' for k, v in d.items())
    return f" delta_from_seq={old['seq']} span_s={t-start:.3f} {detail}"


def timeline(rows, origin_ns):
    """One timestamp per received batch. Never interpolate device or gesture times."""
    fields = {
        'F9': PATH,
        'FD': ('ws_pid', 'ws_pid_changes', 'ws_bsd_returns', 'ws_last_bsd', 'ws_exits',
               'watchdog_3e9', 'watchdog_other'),
        'FE': DPU_COUNTS,
        'FB': ('contact_frames', 'active_contacts', 'hid_paired', 'hid_down', 'hid_up', 'hid_errors'),
        'DF': TOUCH_PATH,
        'DC': TOUCH_LIVE,
        'D5': TOUCH_QUIET,
        'D6': TOUCH_STABILITY,
        'D7': HID_QUEUE,
        'FC': ('present_attempts', 'deferred', 'lock_busy', 'writer_pending', 'copy_changed'),
        'EB': ('ws_ok', 'ws_error', 'gui_bits'),
        'E1': CQ_WAIT,
        'E2': PAGES,
        'F6': S1_COST,
        'F4': S1_PAGES,
        'E0': S1_DIAG,
        'D8': S1_REVOKES,
    }
    # FB and DF deltas are kept together in --touch. The active contact
    # gauge and the PID in FD are not cumulative counters.
    intervals = {'F9': (12, PATH), 'FE': (14, DPU_COUNTS), 'E1': (117, CQ_WAIT[2:]),
                 'E2': (2, PAGES), 'F6': (44, S1_COST), 'F4': (92, S1_PAGES), 'E0': (0, S1_DIAG),
                 'D8': (3, S1_REVOKES), 'D6': (39, TOUCH_STABILITY),
                 'D5': (41, TOUCH_QUIET), 'D7': (43, QUEUE_COUNTS)}
    last = {}
    previous = None
    for t, packet in rows:
        stamp = datetime.fromtimestamp(origin_ns / 1e9 + t, timezone.utc).astimezone()
        prefix = f'{stamp.isoformat(timespec="milliseconds")} +{t:.3f}s'
        if packet is None:
            last.clear()
            yield prefix + ' GAP'
        else:
            for label, keys in fields.items():
                values = counters(packet, keys)
                if values is None:
                    continue
                extra = ''
                if label == 'FB':
                    extra = ' goodix=' + (stage_name(packet.get('goodix_stage')) or 'unknown')
                elif label == 'D7':
                    state = queue_state(packet)
                    extra = f" state={state or 'invalid'} generation={packet['hid_status'] >> 8}"
                    if state == 'ready':
                        extra += f" empty={int(packet['hid_head'] == packet['hid_tail'])}"
                elif label == 'DF':
                    paired = previous and previous['seq']+1 == packet['seq'] and counters(previous, TOUCH)
                    extra = ' paired' if paired else ' unpaired'
                elif label == 'FD':
                    paired = (previous and previous['seq'] + 1 == packet['seq']
                              and counters(previous, PATH))
                    extra = ' paired' if paired else ' unpaired'
                detail = ''
                if label in intervals:
                    slot, cumulative = intervals[label]
                    if packet['seq'] % (32 if label == 'E2' else 128) == slot:
                        if label in last:
                            detail = interval_detail(label, cumulative, last[label], t, packet)
                        last[label] = t, packet
                yield (f"{prefix} seq={packet['seq']} tick={packet['tick']} {label}{extra} "
                       + ' '.join(f'{k}={v}' for k, v in zip(keys, values)) + detail)
                break
        previous = packet


def touch_intervals(rows, origin_ns):
    """Both DF and optional DC freeze at FB. Never join across a missing partner."""
    def stamp(t):
        return datetime.fromtimestamp(origin_ns/1e9 + t, timezone.utc).astimezone().isoformat(timespec='milliseconds')

    last = None
    seen = False
    for i, (t, p) in enumerate(rows):
        if p is None:
            last = None
            continue
        if 'contact_frames' not in p:
            continue
        fb = counters(p, TOUCH)
        paired = counters(p, ('hid_paired',))
        if not fb or paired not in ((0,), (1,)) or p['seq'] & 127 != 36:
            last = None
            continue
        q = rows[i+1][1] if i+1 < len(rows) else None
        df = counters(q, TOUCH_PATH) if q and q['seq'] == p['seq']+1 else None
        r = rows[i+2][1] if df and i+2 < len(rows) else None
        live = counters(r, TOUCH_LIVE) if r and r['seq'] == p['seq']+2 else None
        if last:
            prev_t, prev, prev_fb, prev_df, prev_live = last
            change = counter_delta(prev_fb, fb)
            if (change and p['seq'] == prev['seq']+128 and p['tick'] > prev['tick']
                    and 0 < t-prev_t <= MAX_GAP and p['hid_paired'] >= prev['hid_paired']):
                seen = True
                line = (f"{stamp(prev_t)}..{stamp(t)} seq={prev['seq']}..{p['seq']} "
                        f"paired={prev['hid_paired']}->{p['hid_paired']} FB delta "
                        + ' '.join(f'{k}={v}' for k, v in zip(TOUCH, change)))
                if change[0] and not any(change[1:]) and prev['hid_paired']:
                    line += ' contacts without new paired HID reports'
                path = counter_delta(prev_df, df)
                if path:
                    line += ' DF delta ' + ' '.join(f'{k}={v}' for k, v in zip(TOUCH_PATH, path))
                    # Independent snapshots. Equality is evidence about the
                    # counters only, never proof that a real gesture was lost.
                    counts = dict(zip(TOUCH_PATH, path))
                    if (prev['hid_paired'] and change[0] and not any(change[1:]) and
                            counts['touch_unconfirmed'] == change[0] and not any(path[2:])):
                        line += ' unconfirmed delta matches contact frames'
                else:
                    line += ' DF unavailable' if prev_df is None or df is None else ' DF counter decreased'
                if prev_live or live:
                    delta = counter_delta(prev_live, live)
                    if delta:
                        line += ' DC delta ' + ' '.join(f'{k}={v}' for k, v in zip(TOUCH_LIVE, delta))
                        stages = [stage_name(x.get('goodix_stage')) or 'unknown' for x in (prev,p)]
                        line += f' goodix={stages[0]}->{stages[1]}'
                        if stages[1].endswith('/stopped'):
                            line += ' worker stopped'
                        elif not delta[0] and stages[0] == stages[1] and stages[1] in ('reading','first-frame','baseline'):
                            line += ' no loop progress'
                            if prev_live[-2] == prev_live[-1]+1 and not any(delta[-2:]):
                                line += ' inside sink notification at both samples'
                    else:
                        line += ' DC unavailable' if not prev_live or not live else ' DC counter decreased'
                yield line
        last = t, p, fb, df, live
    if not seen:
        yield 'No consecutive FB samples'


def windows(rows):
    """Yield only consecutive and internally consistent F9 observations."""
    current = None
    for index, (t, packet) in enumerate(rows):
        if packet is not None and 'ws_enter' not in packet:
            continue
        path = counters(packet, PATH) if packet else None
        if path and not (path[0] >= path[1] >= path[2] and path[3] >= path[4] and path[5] >= path[6]):
            path = None
        if current and (path != current or packet['seq'] != rows[last][1]['seq'] + 128
                        or t - rows[last][0] > MAX_GAP
                        or packet['tick'] <= rows[last][1]['tick']):
            if rows[last][0] - rows[first][0] >= 10:
                yield first, last, current
            current = None
        if path and path[0]:
            if not current:
                current, first = path, index
            last = index
    if current and rows[last][0] - rows[first][0] >= 10:
        yield first, last, current


def storage_window(window, labels=None):
    """Use only slots strictly inside this contiguous F9 interval, without extrapolation."""
    groups = (
        ('E2', 32, 2, PAGES),
        ('E3', 32, 8, ('counter_hz', 'ufs_ticks', 'ufs_commands')),
        ('F6', 128, 44, S1_COST),
        ('E0', 128, 0, S1_DIAG),
        ('D8', 128, 3, S1_REVOKES),
        ('F2', 128, 116, ('cq_short', 'cq_deadline', 'cq_backoff', 'cq_missed')),
        ('E1', 128, 117, CQ_WAIT),
    )
    for label, period, slot, keys in groups:
        if labels is not None and label not in labels:
            continue
        slots = [(t,p) for t,p in window if p['seq'] % period == slot]
        if len(slots)<2 or not any(keys[0] in p for _,p in slots):
            continue
        a, b = slots[0][1], slots[-1][1]
        prefix = f"  UFS {label} seq={a['seq']}..{b['seq']} {slots[0][0]:.2f}-{slots[-1][0]:.2f}s"
        values = [tuple(p.get(k) for k in keys) for _,p in slots]
        if any(type(v) is not int or not 0<=v<1<<(64 if k=='ufs_ticks' else 32)
               for sample in values for k,v in zip(keys,sample)):
            yield prefix + ' incomplete, comparison skipped'
            continue
        if (any(y<x for left,right in zip(values,values[1:]) for x,y in zip(left,right))
                or any(k in keys and a[k]!=b[k] for k in ('counter_hz','cq_hz','cq_mode'))
                or not a.get('counter_hz',1) or not a.get('cq_hz',1) or a.get('cq_mode',1) not in CQ_MODES):
            yield prefix + ' counter reset or configuration changed, comparison skipped'
            continue
        delta = {k:b[k]-a[k] for k in keys}
        if label=='E2':
            detail = (f"physical_MiB={delta['disk_pages']/256:.2f} "
                      f"demand_MiB={delta['demand_pages']/256:.2f}")
        elif label=='E3':
            detail = f"batches={delta['ufs_commands']} service_s={delta['ufs_ticks']/a['counter_hz']:.3f}"
        elif label=='E1':
            detail = f"mode={a['cq_mode']} " + ' '.join(f'{k}={delta[k]}' for k in keys[2:])
            if delta['cq_timed']:
                detail += f" mean_us={delta['cq_elapsed_us']/delta['cq_timed']:.2f}"
        else:
            detail = ' '.join(f'{k}={v}' for k,v in delta.items())
        yield f'{prefix} delta {detail}'


def meter_batch(records, costs=None):
    """The shipped guest uses one probe and two queries per read pass."""
    if len(records)!=13 or any(r is None for r in records):
        return
    for a,b in zip(records,records[1:]):
        if (a[5] is None or b[5] is None or b[5]!=a[5]+1 or a[2]!=b[2] or
                not 0<b[1]-a[1]<=a[2]*MAX_GAP or b[3]<a[3] or b[4]<a[4]):
            return
    yield ('Possible complete guest test (13 consecutive queries). Grouping assumes no other '
           'registry clients. Global device traffic includes background reads, file speed unknown.')
    for i,(jobs,size) in enumerate(((1,64),(4,48),(7,40))):
        for j,label in enumerate(('first','repeat')):
            k=1+i*4+j*2
            a,b=records[k:k+2]
            elapsed=(b[1]-a[1])/a[2]
            mb=(b[3]-a[3])*4096/1e6
            ratio=(b[3]-a[3])/(jobs*size*256)
            note=' low device coverage' if ratio<0.8 else ' extra reads' if ratio>1.2 else ''
            yield (f'  {jobs}x{size}MiB {label} q={a[5]}..{b[5]} seconds={elapsed:.6f} '
                   f'physical_MB={mb:.3f} physical_MB/s={mb/elapsed:.2f} device/file={ratio:.2f}{note}')
            if not costs or not (old:=costs.get(a[5])) or not (new:=costs.get(b[5])):
                continue
            # Refuse counter wraps, overlapping samples and torn data.
            if any(y<x for x,y in zip(old,new)):
                continue
            n,pages,wait,other,lock,sync,validate,verify=[y-x for x,y in zip(old,new)]
            if not n or not 5*n<=pages<=256*n:
                continue
            yield (f'    q={a[5]}..{b[5]} root_direct={n} direct_MiB={pages/256:.2f} '
                   f'mean_KiB={4*pages/n:.1f} cumulative_ms (overlap) '
                   f'wait={wait/1000:.2f} setup_release={other/1000:.2f} verify={verify/1000:.2f} '
                   f'global_s1_lock={lock/1000:.2f} sync={sync/1000:.2f} validate={validate/1000:.2f}')


def root_read_sample(mark):
    """Cumulative completed root reads. Parallel waits overlap in wall time."""
    if mark.startswith('MARK ROOT RATE '):
        m=re.fullmatch(r'MARK ROOT RATE ms=(\d{1,10}) active=(\d{1,10}) raised=(\d{1,10})',mark)
        if m:
            ms,active,raised=map(int,m.groups())
            if 0<ms<=0xffffffff and 0<active<=0xffffffff and raised<=min(active*2,0xffffffff):
                return f'Root load end_ms={ms} samples={active} increased_domain_requests={raised}'
        return None
    if mark.startswith('MARK ROOT SNOOP '):
        if (m:=re.fullmatch(r'MARK ROOT SNOOP (1|2|3|[123][1-7])',mark)):
            status={'1':'coherent after three trials','3':'disabled after verification mismatch'}
            return f"Root DMA cache mode={status.get(m[1],'explicit')} result={m[1]}"
        return
    if mark.startswith('MARK ROOT BATCH '):
        match = re.fullmatch(r'MARK ROOT BATCH ([0-9a-f]{1,8}) ([0-9a-f]{1,8}) '
                             r'([0-9a-f]{1,8}) ([0-9a-f]{1,8})', mark)
        if not match:
            return
        count, groups, mixed, joined = (int(x,16) for x in match.groups())
        if not count or groups+mixed+joined > count or joined > 3*groups:
            return
        return (f'Root admission replies={count} standalone_groups={groups} on_revoke={mixed} '
                f'joined={joined} publications_saved={mixed+joined}')
    if mark.startswith('MARK ROOT DMA '):
        match = re.fullmatch(r'MARK ROOT DMA ([0-9a-f]{1,8}) ([0-9a-f]{1,8}) ([0-9a-f]{1,8}) '
                             r'([0-9a-f]{1,16}) ([0-9a-f]{1,16})', mark)
        if not match:
            return
        count, pages, wide, wait, other = (int(x,16) for x in match.groups())
        if not count or wide>count or not count*5+wide*52 <= pages <= count*56+wide*200:
            return
        return (f'Root direct cumulative reads={count} pages={pages} avg_KiB={4*pages/count:.2f} '
                f'over_224KiB={wide} wait_us_per_read={wait/(19.2*count):.2f} '
                f'setup_teardown_us_per_read={other/(19.2*count):.2f}')
    match = re.fullmatch(r'MARK ROOT READ n=(\d{1,10}) pages=(\d{1,10}) wide=(\d{1,10}) '
                         r'wait_us=(\d{1,20}) inv_us=(\d{1,20})', mark)
    if not match:
        return
    count, pages, wide, wait, inv = map(int, match.groups())
    if not (0 < count < 1<<32 and 0 <= wide <= count and pages < 1<<32 and
            count*5+wide*52 <= pages <= count*56+wide*200 and max(wait,inv)<1<<64):
        return
    return (f'Root staged cumulative reads={count} pages={pages} avg_KiB={4*pages/count:.2f} '
            f'over_224KiB={wide} wait_us_per_read={wait/count:.2f} '
            f'invalidate_us_per_read={inv/count:.2f}')


def meter_windows(rows, origin_ns):
    """Other registry clients may query too. Packet time is not device time."""
    previous = None
    records = []
    costs = {}
    yield ('Registry queries, global UFS in decimal MB/s. Device ticks only. '
           'Samples may be rate-limited. Do not infer a file workload from a pair.')
    for _,packet in rows:
        if packet is None:
            yield from meter_batch(records,costs)
            costs = {}
            records = []
            previous = None
            continue
        if 'root_read_mark' in packet:
            mark = packet['root_read_mark']
            if previous and re.fullmatch(r'MARK ROOT IO(?: [0-9a-f]{1,8}){9}',mark):
                q,*values=(int(x,16) for x in mark.split()[3:])
                if q==previous[5]:
                    costs[q]=values if q not in costs else None
            sample = root_read_sample(mark)
            if sample:
                yield sample
        if 'meter_mark' not in packet:
            continue
        mark = packet['meter_mark']
        m = re.fullmatch(r'MARK UFSMETER t=(\d{1,20}) hz=(\d{1,10}) p=(\d{1,10}) d=(\d{1,10}) err=0',mark)
        query = None
        if not m:
            m = re.fullmatch(r'MARK METER2 q=(\d{1,10}) t=(\d{1,20}) h=(\d{1,10}) p=(\d{1,10}) d=(\d{1,10})',mark)
            if not m or not 0<int(m[1])<1<<32:
                records.append(None)
                previous = None
                continue
            query = int(m[1])
        tick,hz,pages,demand = map(int,m.groups()[-4:])
        if not (0<tick<1<<64 and 0<hz<1<<32 and max(pages,demand)<1<<32):
            records.append(None)
            previous = None
            continue
        seq = packet['seq']
        extra = ''
        if previous:
            old,at,freq,p,d,prior = previous
            if freq==hz and tick-at>hz*MAX_GAP:
                yield from meter_batch(records,costs)
                costs = {}
                records = []
            if (prior is None)!=(query is None) or (query is not None and query!=prior+1):
                extra=' query discontinuity'
            elif freq==hz and 0<tick-at<=hz*MAX_GAP and pages>=p and demand>=d:
                span = (tick-at)/hz
                mb = (pages-p)*4096/1e6
                extra = (f' from_seq={old} seconds={span:.6f} physical_MB={mb:.3f} '
                         f'demand_MB={(demand-d)*4096/1e6:.3f} physical_MB/s={mb/span:.2f}')
        yield f'seq={seq} {mark}{extra}'
        previous = seq,tick,hz,pages,demand,query
        records.append(previous)
    yield from meter_batch(records,costs)


def valid_perf(packet):
    v=counters(packet,('perf_version','perf_error','cpu0_khz','cpu1_khz','perf_mode','peak_deci_c'))
    if (v and v[:2]==(0x40000,0) and 0<min(v[2:4]) and max(v[2:4])<=10000000
            and v[4] in (0,1,3,4,5) and v[5]<=2047):
        return v


def unpressed_samples(rows):
    """Select F1 within paired, quiet FB spans. This does not imply system idle."""
    for connected,chunk in groupby(rows,lambda x:x[1] is not None):
        if not connected:
            continue
        run=list(chunk)
        for i in range(192,len(run)-64):
            t,p=run[i]
            if p['seq']%128!=100 or not (v:=valid_perf(p)):
                continue
            # Expect three adjacent FBs, with F1 halfway through the final
            # interval. Require a quiet lead-in before classifying the sample.
            points=[run[i+offset] for offset in (-192,-64,64)]
            if not (4<=t-points[0][0]<=MAX_GAP and points[0][0]<points[1][0]<t<points[2][0]
                    and points[2][0]-t<=MAX_GAP):
                continue
            if not all(counters(q,TOUCH+('active_contacts','hid_paired','goodix_stage','touch_events')) and q['hid_errors']==0 and
                       q.get('active_contacts')==0 and q.get('hid_paired')==1 and
                       q.get('goodix_stage')==9 and q.get('touch_events',0)&15==15 and
                       q['seq']==p['seq']+offset for (_,q),offset in zip(points,(-192,-64,64))):
                continue
            if len({counters(q,TOUCH) for _,q in points})==1:
                yield t,v


def dvfs_window(s):
    m=re.fullmatch(r'MARK DVFS ms=(\d{1,10}) n=(\d{1,10}) bg=(\d{1,10}) qos=(\d{1,10}) cut=(\d{1,10}) off=(\d{1,10}) pk=(\d{1,4})(?: g([0-9a-f]{1,8})(?:/([0-9a-f]{1,8}))?)?',s)
    if m:
        ms,n,bg,qos,cut,off,pk=map(int,m.groups()[:7])
        # EDGE may also reduce an interactive CPU floor. Only withdrawals
        # are necessarily background. g is the subset trimmed for WS work.
        graphics,early=(int(m[i] or '0',16) for i in (8,9))
        if (ms<=0xffffffff and 0<n<=0xffffffff and off<=bg and
                off+graphics<=cut<=n and bg+qos+graphics<=n and early<=n and pk<=2047):
            return ms,n,bg,qos,cut,off,pk


def power_windows(rows, origin_ns):
    """Use device timestamps, keep battery and USB measurements separate."""
    decode=run_path(str(Path(__file__).with_name('daily-report.py')))['power_sample']
    yield 'USB input includes charging. Battery current is raw. Neither is whole-device power.'
    count=0
    for _,p in rows:
        if not p or 'power_mark' not in p:continue
        m=re.fullmatch(r'MARK DAILY POWER((?: -?\d{1,10}){8})',p['power_mark'])
        if not m:continue
        row=decode(tuple(map(int,m[1].split())))
        if not row:continue
        count+=1
        yield row
    if not count:yield 'No complete power samples in this USB session.'


def thermal_windows(rows, origin_ns):
    """Report snapshots, not frequency residency, watts or case temperature."""
    yield ('F1 samples are cached firmware level readbacks and peak valid TSENS readings. '
           'Neither residency nor skin/battery temperature. I/O and touch deltas span their own slots.')
    seen=set()
    window_peaks=[]
    for t,p in rows:
        if not p or 'perf_mark' not in p:
            continue
        s=p['perf_mark']
        if s in seen:
            continue
        m=re.fullmatch(r'MARK OPP top=(\d{1,10})/(\d{1,10}) cap=(\d{1,10})/(\d{1,10}) prime4=(\d{1,10})',s)
        if m:
            a,b,c,d,prime=map(int,m.groups())
            if (0<min(a,b,c,d) and max(a,b,c,d)<=0xffffffff and
                    (not prime or 4000000<prime<=min(b,d))):
                yield f'  {s} kHz (table only, no claim that a level was applied)'
                seen.add(s)
            continue
        if window:=dvfs_window(s):
            yield f'  {s} (worker samples, pk in tenths C)'
            if window[-1]:window_peaks.append(window[-1])
            seen.add(s)
    if window_peaks:
        yield (f'DVFS recorded_windows={len(window_peaks)} TSENS_peak_C={max(window_peaks)/10:.1f} '
               f'windows_ge74C={sum(x>=740 for x in window_peaks)} '
               f'windows_ge80C={sum(x>=800 for x in window_peaks)} '
               '(maxima only, not duration or throttle events)')

    def span(part,field):
        points=[(at,p[field]) for at,p in part if counters(p,(field,))]
        if (len(points)<2 or points[-1][0]<=points[0][0] or
                any(b<a or end-start>MAX_GAP for (start,a),(end,b) in zip(points,points[1:]))):
            return 'unknown'
        delta=points[-1][1]-points[0][1]
        amount=str(delta) if field=='contact_frames' else f'{delta/256:.2f}'
        return f'{amount}@{points[0][0]:.1f}-{points[-1][0]:.1f}s'

    quiet=list(unpressed_samples(rows))
    if quiet:
        temperatures=[v[5] for _,v in quiet]
        high=[sum(v[k]>cap for _,v in quiet) for k,cap in ((2,2000000),(3,2200000))]
        yield (f'Paired, unchanged contact/HID counters across 3 FB slots: n={len(quiet)} '
               f'over2000/2200MHz={high[0]}/{high[1]} '
               f'TSENS_C_min/mean/max={min(temperatures)/10:.1f}/'
               f'{sum(temperatures)/(10*len(quiet)):.1f}/{max(temperatures)/10:.1f} '
               '(background tasks and previous touches may still affect the reading)')
    valid=invalid=high0=high1=0
    maxima=[0,0,0]
    peaks=[0,0]
    for connected,chunk in groupby(rows,lambda x:x[1] is not None):
        if not connected:
            continue
        for minute,batch in groupby(chunk,lambda x:int(x[0]//60)):
            part=list(batch)
            samples=[]
            for _,p in part:
                if 'perf_version' not in p:
                    continue
                v=valid_perf(p)
                if not v:
                    invalid+=1
                    continue
                samples.append(v)
            if not samples:
                continue
            ts=[v[5] for v in samples]
            for k,idx in enumerate((2,3,5)):
                top=max(v[idx] for v in samples)
                if k<2 and top>=maxima[k]:
                    if top>maxima[k]:
                        peaks[k]=0
                    peaks[k]+=sum(v[idx]==top for v in samples)
                maxima[k]=max(maxima[k],top)
            n=len(samples)
            h0=sum(v[2]>2496000 for v in samples)
            h1=sum(v[3]>2668800 for v in samples)
            high0+=h0
            high1+=h1
            valid+=n
            yield (f'  +{minute*60}s seq={part[0][1]["seq"]}..{part[-1][1]["seq"]} '
                   f'n={n} TSENS_C_min/mean/max={min(ts)/10:.1f}/{sum(ts)/(10*n):.1f}/{max(ts)/10:.1f} '
                   f'over2496/2668.8MHz={h0}/{h1} '
                   f'contact_frames={span(part,"contact_frames")} physical_MiB={span(part,"disk_pages")}')
    if valid:
        yield (f'F1 valid={valid} rejected={invalid} max_C={maxima[2]/10:.1f} '
               f'max_kHz={maxima[0]}/{maxima[1]} over2496/2668.8MHz={high0}/{high1} '
               f'samples_at_domain_peak={peaks[0]}/{peaks[1]}')
    else:
        yield f'F1 unavailable rejected={invalid}'


def launch_clock_window(run, press, start):
    """Enclose the two device times using FF anchors without interpolating any USB ticks."""
    anchors = []
    for i,(_,p) in enumerate(run):
        if p['seq']%128 != 15 or 'mach_ms' not in p:
            continue
        if not counters(p,('mach_ms','clock_hz')) or not p['clock_hz']:
            continue
        if not all(type(p.get(k)) is int and 0<p[k]<1<<64 for k in ('raw_ticks','mach_ticks')):
            continue
        anchors.append((i,p))
    # No time conversion at wrap, clock resets or overlapping device epochs.
    if any(a['mach_ms']>=b['mach_ms'] for (_,a),(_,b) in zip(anchors,anchors[1:])):
        return
    before = [(j,i,p) for j,(i,p) in enumerate(anchors) if p['mach_ms']<press]
    after = [(j,i,p) for j,(i,p) in enumerate(anchors) if p['mach_ms']>start]
    if not before or not after:
        return
    left,a,first = before[-1]
    right,b,last = after[0]
    if last['mach_ms']-first['mach_ms']>MAX_GAP*1000:
        return
    for (_,p),(_,q) in zip(anchors[left:right],anchors[left+1:right+1]):
        if (q['seq']-p['seq']!=128 or p['clock_hz']!=q['clock_hz']
                or p['mach_ticks']>=q['mach_ticks'] or p['raw_ticks']>=q['raw_ticks']):
            return
        raw_ms = (q['raw_ticks']-p['raw_ticks'])*1000/p['clock_hz']
        if abs(raw_ms-(q['mach_ms']-p['mach_ms']))>3:
            return
    yield (f"  FF seq={first['seq']}..{last['seq']} mach_ms={first['mach_ms']}..{last['mach_ms']} "
           'brackets input and exec. The following full counter spans include surrounding work.')
    # E2/E3 occur every 32 packets, E0 every 128. Include the last sample
    # before the left FF and the first sample following the right FF.
    for label,period,slot in (('E2',32,2),('E3',32,8),('E0',128,0)):
        lo=a-(first['seq']-slot)%period
        hi=b+(slot-last['seq'])%period
        if lo>=0 and hi<len(run) and 0<run[hi][0]-run[lo][0]<=MAX_GAP*2:
            yield from storage_window(run[lo:hi+1],(label,))


def launch_windows(rows, origin_ns):
    """Report true clock brackets separately from the delayed exec delivery."""
    Session = run_path(str(Path(__file__).with_name('app-pressure.py')))['Session']
    yield ('UFS and frequency samples are system-wide. FF uses device uptime. Delivery windows '
           'may lag the actual exec by many seconds. Window-ready time unknown.')
    for valid, chunk in groupby(rows, lambda row: row[1] is not None):
        if not valid:
            continue
        run = list(chunk)
        session, events, vm = Session(), {}, {}
        for pos, (_, packet) in enumerate(run):
            text = packet.get('launch_mark')
            if not text:
                continue
            key = session.add(text)
            if key:
                events.setdefault(key, pos)
            m = re.fullmatch(r'MARK VM4K ms=(\d+) free=(\d+) goal=(\d+) avail=(\d+) wire=(\d+) comp=(\d+)', text)
            if m:
                ms, free, goal, avail, wire, comp = map(int, m.groups())
                if max(ms, free, goal, avail, wire, comp) <= 0xffffffff:
                    vm[ms] = (free, goal, avail, comp)
        for name, start, delta, source in session.launch_intervals():
            press = start - delta
            votes = session.vote_samples[(press, start if source == 'EXECBOOST' else None)]
            vote = 'ambiguous vote'
            if len(votes) == 1:
                at, warm = next(iter(votes))
                vote = f'vote_ms={at} warm={warm}'
            i = events[start, name]
            t, packet = run[i]
            seq = packet['seq']
            received = datetime.fromtimestamp(origin_ns / 1e9 + t, timezone.utc).isoformat(timespec='milliseconds')
            yield (f'{name} {source} input_ms={press} {vote} exec_ms={start} gap_ms={delta} '
                   f'exec_received={received} +{t:.3f}s seq={seq}')
            samples = [(ms, v) for ms,v in vm.items() if press <= ms < press + 6000]
            if samples:
                when, (free, goal, _, _) = min(samples, key=lambda pair: pair[1][0])
                yield (f'  VM4K input..+6s n={len(samples)} min_free={free} goal_at_min={goal} '
                       f'min_at_ms={when} min_avail={min(v[2] for _,v in samples)} '
                       f'peak_comp={max(v[3] for _,v in samples)} pages')
            yield from launch_clock_window(run, press, start)
            yield '  Delivery only (not launch activity)'
            # Align to the E0 cycle enclosing exec. If the exec packet precedes
            # the first E2/E3 slot in that cycle, move that stream back one slot.
            base = i - seq % 128
            for label, offset in (('E0', 0), ('E2', 2), ('E3', 8)):
                a = base + offset
                if a > i:
                    a -= 32
                b = a + 128
                if a < 0 or b >= len(run) or not 0 < run[b][0] - run[a][0] <= MAX_GAP:
                    yield f'  UFS {label} incomplete cycle, comparison skipped'
                    continue
                detail = list(storage_window(run[a:b+1], (label,)))
                yield from detail or [f'  UFS {label} samples unavailable']
            if base >= 0 and base+128 < len(run) and 0 < run[base+128][0] - run[base][0] <= MAX_GAP:
                for at,p in run[base:base+128]:
                    sample = counters(p, ('cpu0_khz', 'cpu1_khz', 'peak_deci_c', 'perf_error'))
                    if sample and not sample[3] and sample[2] < 2000:
                        yield (f"  PDP seq={p['seq']} +{at:.3f}s cpu_khz={sample[0]}/{sample[1]} "
                               f"peak_deci_c={sample[2]}")


def touch_during_stall(window):
    """Use only complete FB/DF/DC triples inside one unchanged F9 window."""
    samples = []
    fields = TOUCH + TOUCH_PATH + TOUCH_LIVE
    for i, (t, fb) in enumerate(window):
        if not fb:
            return
        if fb['seq'] % 128 != 36:
            continue
        if (i+2 >= len(window) or not window[i+1][1] or not window[i+2][1]
                or counters(fb, ('hid_paired', 'goodix_stage')) != (1, 9)):
            return
        df, dc = window[i+1][1], window[i+2][1]
        if df['seq'] != fb['seq']+1 or dc['seq'] != fb['seq']+2:
            return
        a, b, c = counters(fb, TOUCH), counters(df, TOUCH_PATH), counters(dc, TOUCH_LIVE)
        if not a or not b or not c:
            return
        values = a+b+c
        if samples:
            prev_t, prev, old = samples[-1]
            if (fb['seq'] != prev['seq']+128 or fb['tick'] <= prev['tick']
                    or not 0 < t-prev_t <= MAX_GAP or not counter_delta(old, values)):
                return
        samples.append((t, fb, values))
    if len(samples) < 2:
        return
    start, first, before = samples[0]
    end, last, after = samples[-1]
    diff = dict(zip(fields, counter_delta(before, after)))
    if diff['hid_down'] or diff['hid_up']:
        yield (f"  HID during unchanged F9 seq={first['seq']}..{last['seq']} "
               f"{start:.3f}-{end:.3f}s delta " + ' '.join(f'{k}={v}' for k, v in diff.items()))


def stall_queue_stats(window):
    """D7 samples strictly inside one unchanged F9 window, or the reason to skip."""
    points = [(t, p) for t, p in window if p and p['seq'] % 128 == 43]
    if not any('hid_sample' in p for _, p in points):
        return None, None
    if any(not counters(p, HID_QUEUE) or not queue_state(p) for _, p in points):
        return None, 'incomplete D7, comparison skipped'
    states = sorted({queue_state(p) for _, p in points})
    generations = {p['hid_status'] >> 8 for _, p in points}
    if len(points) < 2 or states != ['ready'] or len(generations) != 1:
        return None, f"states={','.join(states)} generations={len(generations)} comparison skipped"
    changes = 0
    for (s, a), (t, b) in zip(points, points[1:]):
        if not queue_change(a, b, t, s):
            return None, 'stale, discontinuous or inconsistent D7, comparison skipped'
        changes += a['hid_head'] != b['hid_head']
    start, a = points[0]
    end, b = points[-1]
    attempts, drops, notifications = counter_delta(counters(a, QUEUE_COUNTS), counters(b, QUEUE_COUNTS))
    nonempty = sum(p['hid_head'] != p['hid_tail'] for _, p in points)
    return dict(first=a['seq'], last=b['seq'], start=start, end=end, generation=a['hid_status'] >> 8,
                attempts=attempts, drops=drops, accepted=attempts-drops, notifications=notifications,
                head_changes=changes, nonempty=nonempty, samples=len(points)), None


def queue_during_stall(window):
    data, reason = stall_queue_stats(window)
    prefix = '  HID queue during unchanged F9 '
    if reason:
        yield prefix + reason
    if data:
        yield prefix + ("seq={first}..{last} {start:.3f}-{end:.3f}s generation={generation} "
                        "attempts={attempts} drops={drops} accepted={accepted} notifications={notifications} "
                        "head_changes_observed={head_changes} nonempty_samples={nonempty}/{samples}").format(**data)


def report(samples, limit):
    rows = [(t, p) for t, p in samples if t <= limit]
    kills = {}
    for t, p in rows:
        if p and 'watchdog_exit' in p:
            kills.setdefault(p['event'], (t, *p['watchdog_exit']))
    yield f'EXIT text watchdog 0x3e9 observed={len(kills)} (may be incomplete)'
    if kills:
        first_kill = next(iter(kills.values()))[0]
        yield '  ' + ' '.join(f'{t:.1f}s/{pid} {name}' for t, pid, name in kills.values())
        if limit - first_kill >= 20:
            yield '  first 20s from first observed EXIT: ' + str(sum(
                t - first_kill < 20 for t, _, _ in kills.values()))
    drops = [v[0] for _, p in rows if p and (v := counters(p, ('dropped',)))]
    if drops:
        yield f'queue drops peak={max(drops)} (all event types)'
    fd = [(t, v) for t, p in rows if p and (v := counters(p, ('watchdog_3e9', 'watchdog_other')))]
    if fd:
        t, (wd, other) = fd[-1]
        yield f'FD last at {t:.1f}s system watchdog SIGKILL since boot 0x3e9={wd} other={other}'
    else:
        yield 'FD unavailable'
    for first, last, path in windows(rows):
        begin, a = rows[first]
        end, b = rows[last]
        yield (f"{begin:.1f}-{end:.1f}s tick={a['tick']}-{b['tick']} WS PATH "
               + ' '.join(map(str, path)))
        # Each FD must be the immediate successor of an F9 in this window.
        # A missing partner cannot be replaced by a later, unrelated packet.
        window = rows[first:last+1]
        yield from storage_window(window)
        yield from touch_during_stall(window)
        yield from queue_during_stall(window)
        partners = []
        display = []
        for i, (_, p) in enumerate(window, first):
            if 'ws_enter' not in p:
                continue
            q = rows[i+1][1] if i+1 < len(rows) else None
            partners.append(q if q and q['seq']==p['seq']+1 and 'ws_bsd_returns' in q else None)
            # Slot 13 may have a regular packet before the first FD. A gap
            # in either position still breaks the F9 -> FE comparison.
            r = rows[i+2][1] if i+2 < len(rows) else None
            display.append(r if q and r and r['seq']==p['seq']+2 and 'dpu_latches' in r else None)
        for label, fields in GROUPS.items():
            if fields[0] in ('ws_pid', 'watchdog_3e9', 'sync_calls'):
                slots = display if fields==DPU_COUNTS else partners
                if not any(slots):
                    continue
                values = [counters(p, fields) if p else None for p in slots]
                if None in values:
                    pair = 'F9/FE' if fields==DPU_COUNTS else 'F9/FD'
                    yield f'  {label} incomplete {pair} pairs, comparison skipped'
                    continue
            else:
                values = [v for _, p in window if (v := counters(p, fields))]
            if len(values) < 2:
                continue
            if fields[0] in ('dock_pid', 'ws_pid') and any(v[0] != values[0][0] for v in values):
                yield f'  {label} PID changed, comparison skipped'
                continue
            if any(any(y < x for x, y in zip(left, right)) for left, right in zip(values, values[1:])):
                yield f'  {label} counter decreased, comparison skipped'
                continue
            if fields[0]=='ws_pid' and (not values[0][0] or not values[0][1] or
                    any((v[1],v[3])!=(values[0][1],values[0][3]) for v in values)):
                yield f'  {label} WS identity unconfirmed or changed, comparison skipped'
                continue
            yield f"  {label} " + ' -> '.join('/'.join(map(str, v)) for v in (values[0], values[-1]))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--timeline', action='store_true',
                      help='show display, touch and UFS counters with host timestamps and per-slot deltas')
    mode.add_argument('--touch', action='store_true',
                      help='compare FB and adjacent DF/DC touch counters over contiguous intervals')
    mode.add_argument('--launch', action='store_true',
                      help='show nearby input votes, VM samples and UFS cycles enclosing each received GUI exec')
    mode.add_argument('--meter', action='store_true',
                      help='show device-clock UFS deltas between nearby registry queries')
    mode.add_argument('--power', action='store_true',
                      help='show measured USB input and remaining battery when valid')
    mode.add_argument('--thermal', action='store_true',
                      help='show CPU level and TSENS samples per minute with touch and storage activity')
    parser.add_argument('directories', type=Path, nargs='+')
    args = parser.parse_args()
    captures = []
    for path in args.directories:
        try:
            origins = {}
            entries = read(path, origins)
        except (ValueError, OSError) as error:
            parser.error(str(error))
        if not entries:
            print(f'{path} no EP0 samples')
        if args.timeline or args.touch or args.launch or args.meter or args.thermal or args.power:
            for entry, rows in entries.items():
                if args.power:
                    print(path, f'USB {entry} power samples in device milliseconds')
                    render = power_windows
                elif args.meter:
                    print(path, f'USB {entry} device counter snapshots')
                    render = meter_windows
                else:
                    print(path, f'USB {entry} host batch receive time, from first EP0 sample')
                    render = launch_windows if args.launch else touch_intervals if args.touch else timeline
                    if args.thermal:
                        render = thermal_windows
                for line in render(rows, origins[entry]):
                    print(line)
        else:
            captures.extend((path, entry, rows) for entry, rows in entries.items())
    if captures:
        common = min(rows[-1][0] for _, _, rows in captures)
        for path, entry, rows in captures:
            limit = common if len(args.directories) > 1 else rows[-1][0]
            print(path, f'USB {entry} window={limit:.2f}s total={rows[-1][0]:.2f}s from first EP0 sample')
            print(*report(rows, limit), sep='\n')
