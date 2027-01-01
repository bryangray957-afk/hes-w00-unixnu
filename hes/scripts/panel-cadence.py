"""Separate HD224 TE, INTF1 frame count and successful buffer changes."""
import argparse
from statistics import median
from pathlib import Path
import re
from runpy import run_path

watch = run_path(str(Path(__file__).with_name('desktop-watchdog.py')))
STAMP = re.compile(r'MARK VM4K ms=([0-9]{1,10}) free=\d+ goal=\d+ avail=\d+ wire=\d+ comp=\d+')
FLIP = re.compile(r'MARK DPU (?:FP16|RGBA16|ZERO) ([0-9a-f]{1,8}) [0-5] ([0-9a-f]{1,8})')
SLIP = re.compile('MARK DPU SLIP' + r' ([0-9a-f]{1,8})' * 5)
PACE = re.compile('MARK DPU PACE' + r' ([0-9a-f]{1,8})' * 4)
CAD = re.compile('MARK DPU CAD' + r' ([0-9a-f]{1,8})' * 9)
IDLE = re.compile('MARK DPU IDLERATE' + r' ([0-9a-f]{1,8})' * 3)
DFPS = re.compile('MARK DPU DFPS(OK|REST|BACK|WAKE)?' + r' ([0-9a-f]{1,8})' * 3)
PANEL_RATES = (60,90,120,165,185,240)
CAD_TAG = re.compile(r'MARK DPU CAD(60|90|120|165|185|240)? ')

def cadence_line(msg):
    """Legacy CAD is the 120 Hz format. Keep rates separate across snapshots."""
    tag=CAD_TAG.match(msg)
    if not tag:return None,msg
    return int(tag[1] or 120),'MARK DPU CAD '+msg[tag.end():]

PIPE = re.compile('MARK DPU PIPE' + r' ([0-9a-f]{1,8})' * 7)
TAP = re.compile('MARK DPU TAP' + r' ([0-9a-f]{1,8})' * 6)
CLICK_WAITS = re.compile('MARK DPU WAITS ([0-9a-f]{1,13})' + r' ([0-9a-f]{1,10})' * 6)
CLICK_BINS = re.compile(r'MARK DPU WAITS ([0-9a-f]{1,13}) b([A-Za-z0-9_-]{60})')
CLICK = re.compile('MARK DPU CLICK' + r' ([0-9a-f]{1,8})' * 12)
CLICK_PATH = re.compile('MARK DPU PATH ([0-9a-f]{1,13})' + r' ([0-9a-f]{1,8})' * 10)
CLICK_TASK = re.compile('MARK DPU TASK ([0-9a-f]{1,13})' + r' ([0-9a-f]{1,8})' * 5 +
                        r' ([0-9a-f]{1,16})' + r' ([0-9a-f]{1,8})' * 3)
POOL_UPDATE = re.compile('MARK DPU CA ([0-9a-f]{1,13}) p([0-9a-f]{1,14})' + r'\.([0-9a-f]{1,14})'*3 + r'(?: g([0-9a-f]{1,3})| a([0-9a-f]{1,7}))?')
TIMED_UPDATE = re.compile(r'MARK DPU CA ([0-9a-f]{1,16}) (q[A-Za-z0-9_-]{60}|r[A-Za-z0-9_-]{63})')
TIMED_DIGITS = {c:i for i,c in enumerate('ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_')}
UPDATE = re.compile('MARK DPU CA ([0-9a-f]{1,13})' + r' ([0-9a-f]{1,3})'*4 +
                    '(?:'+r' ([0-9a-f]{1,3})'*10+r'(?: (w[0-9a-f]{1,9}|t[0-9a-f]{1,14}))?)?')
DRAG = re.compile('MARK DPU DRAG' + r' ([0-9a-f]{1,8})' * 12 +
                  r'(?: x([0-9a-f]{1,4})' + r'/([0-9a-f]{1,6})' * 4 + ')?')
ROTATE = re.compile('MARK DPU ROTATE' + r' ([0-9a-f]{1,8})' * 4)
COST = re.compile('MARK DPU COST' + r' ([0-9a-f]{1,8})' * 14 + r'(?: v([0-9a-f]{1,4}))?')
FLOW = re.compile('MARK DPU FLOW' + r' ([0-9a-f]{1,8})' * 13 +
                  r'(?: j([0-9a-f]{1,4})/([0-9a-f]{1,4})/([0-9a-f]{1,5})'
                  r'(?: d([0-9a-f]{1,4})(?:/([0-9a-f]{1,4})'
                  r'(?: s([0-9a-f]{1,4})/([0-9a-f]{1,4}))?)?)?)?')
LOAD = re.compile('MARK DPU LOAD' + r' ([0-9a-f]{1,8})' * 10 +
                  r'(?: g([0-9a-f]{1,4})' + r'/([0-9a-f]{1,4})' * 4 + r'(?: c([0-9a-f]{1,4}))?)?')
OBS3 = re.compile('MARK DPU OBS3' + r' ([0-9a-f]{1,8})' * 10)
OBS3R = re.compile('MARK DPU OBS3R' + r' ([0-9a-f]{1,8})' * 13)
KIND = re.compile('MARK DPU KIND' + r' ([0-9a-f]{1,8})' * 10)
WALK = re.compile('MARK DPU WALK' + r' ([0-9a-f]{1,8})' * 8)
ASYNC = re.compile('MARK DPU ASYNC' + r' ([0-9a-f]{1,8})' * 12 +
                   r'(?: i[0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){3})?')
YIELD = re.compile('MARK DPU YIELD' + r' ([0-9a-f]{1,8})' * 7 +
                   r'(?: w([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){3}))?')
SYNC2 = re.compile('MARK DPU SYNC([24])' + r' ([0-9a-f]{1,8})' * 6)
PRESSURE = re.compile('MARK DPU PRESSURE' + r' ([0-9a-f]{1,8})' * 6)
SPAN = re.compile('MARK DPU SPAN' + r' ([0-9a-f]{1,8})' * 11)
WAKE = {
    '5301':'120Hz-enabled', '5302':'60Hz-fallback', '5303':'property-missing',
    '5304':'hook-inactive', '5305':'120Hz-published', '5306':'60Hz-published',
    '5307':'publish-failed', **{f'53{kind}{i}': f'{name}>={count}'
                              for kind,name in ((1,'unchanged'),(2,'advanced'))
                              for i,count in enumerate((1,64,512),1)}
}
ROUTE = re.compile('MARK DPU (PRIVATE|REJOIN|STABLE)' + r' ([0-9a-f]{1,8})' * 3)
PASS = re.compile('MARK DPU PASS' + r' ([0-9a-f]{1,8})' * 6)
MISS = re.compile('MARK DPU MISS' + r' ([0-9a-f]{1,8})' * 10)
INTF = re.compile('MARK DPU INTF' + r' ([0-9a-f]{1,8})' * 3)
CANCEL = re.compile(r'MARK DPU CANCEL ([01]) ([01]) ([0-8]) ([01])')
AUTO = re.compile('MARK DPU AUTO(COUNT|RESULT)' + r' ([0-9a-f]{1,8})' * 3)
PHASES = ('inherited', 'single-1', 'single-2', 'restore')
OUTCOMES = ('skipped', 'already-single', 'confirmed', 'unchanged', 'restored', 'uncertain')
ROWS = re.compile(r'MARK ROWS (\d{1,3}) audit=0 us=(\d{1,9})/(\d{1,9})')
PRESENT = re.compile(r'MARK DPU PRESENT (\d{1,3}) ok=1 us=(\d{1,9})'
                     r'(?: polls=(\d{1,2}) yield_us=(\d{1,9}))?')
RESTART = tuple('MARK DPU ' + tag + ' ' for tag in
                ('START', 'RATE', 'RATEBACK', 'LOST', 'REVERT', 'ROLLBACK', 'TE_FAIL', 'TIMER',
                 'AUTOCOUNT', 'AUTORESULT', 'HOLD_FAIL', 'CANCEL'))


def legacy(rows):
    """Bracket INTF samples by adjacent device VM timestamps in critical FIFO order.

    Timestamps are quantized to milliseconds. The resulting range is an estimate,
    not a guarantee against preemption between the MMIO read and log enqueue.
    """
    last = before = first = prior = None
    pending = []
    for _, p in rows:
        if p is not None and 'critical_id' not in p:
            continue
        msg = p.get('display_mark', '') if p else ''
        event = p['critical_id'] if p else None
        if event is None or last is None or event != last + 1 or msg.startswith(RESTART):
            before = first = prior = None
            pending.clear()
        last = event
        if m := STAMP.fullmatch(msg):
            now = int(m[1])
            if before is None or not 0 < now - before <= 2000:
                first = prior = None
            else:
                for flip, count in pending:
                    if prior and (flip <= prior[0] or count <= prior[1]):
                        first = None
                    sample = flip, count, before, now + 1
                    if first:
                        n, f, low, high = first
                        dtmin, dtmax = before - high, now + 1 - low
                        if dtmin >= 30000:
                            yield (f'INTF1 flips={n}..{flip} frame_count={f}..{count} delta={count-f} '
                                   f'ms=[{low},{high})..[{before},{now+1}) '
                                   f'interface_Hz~{1000*(count-f)/dtmax:.2f}..{1000*(count-f)/dtmin:.2f} '
                                   f'latches/s~{1000*(flip-n)/dtmax:.2f}..{1000*(flip-n)/dtmin:.2f}')
                    else:
                        first = sample
                    prior = sample
            before = now
            pending.clear()
        elif before is not None and (m := FLIP.fullmatch(msg)):
            flip, count = int(m[1], 16), int(m[2], 16)
            if not flip or count == 0xffffffff:
                before = first = prior = None
                pending.clear()
            else:
                pending.append((flip, count))


def activity(rows, *, include_quiet=False):
    """Use FF immediately after FE as the device time base. FB samples follow FE separately."""
    old = edge = point = None
    for t, p in rows:
        if p is None:
            old = edge = point = None
            continue
        seq = p['seq']
        if seq % 128 == 14:
            edge = p
            point = None
            if (not watch['counters'](p, ('dpu_latches', 'dpu_lost', 'dpu_boot_returns', 'sync_software'))
                    or p['dpu_lost'] or p['dpu_boot_returns']):
                edge = None
        if seq % 128 == 15 and edge:
            clock = p.get('raw_ticks')
            if (p.get('clock_hz') != 19200000 or type(clock) is not int or not 0 < clock < 2**64
                    or seq != edge['seq'] + 1):
                old = edge = None
                continue
            edges=edge.get('sync_edges')
            point = (t, seq, clock, edge['dpu_latches'], edge['sync_software'],
                     edges if type(edges) is int and 0<=edges<=0xffffffff else None)
        if seq % 128 != 36 or not edge:
            continue
        edge = None
        if (not point or not watch['counters'](p, ('contact_frames', 'hid_up', 'active_contacts', 'hid_errors'))
                or p.get('hid_paired') != 1 or p['hid_errors'] or seq != point[1] + 21):
            old = None
            continue
        if old:
            a, num, ticks, flips, software, edges, frames, lifts = old
            dt = (point[2] - ticks) / 19200000
            delta = point[3] - flips
            contacts, up = p['contact_frames'] - frames, p['hid_up'] - lifts
            if (num + 128 == point[1] and 0 < dt <= 20 and 0 < point[0] - a <= 20
                    and delta >= 0 and point[4] >= software and contacts >= 0 and up >= 0
                    and (contacts or include_quiet)):
                interval=(f'counter_ms={ticks//19200}..{point[2]//19200} ' if include_quiet else '')
                # Same FE snapshots and FF clock as latches. A VSync
                # notification may be sent without presenting a new frame.
                rate=''
                if edges is not None and point[5] is not None and point[5]>=edges and point[4]==software:
                    rate=f' sync_edges/s~{(point[5]-edges)/dt:.2f}'
                yield (f'FE seq={num-1}..{point[1]-1} {interval}host=+{a:.2f}..{point[0]:.2f}s '
                       f'device_dt={dt:.3f}s latches={delta} latches/s~{delta/dt:.2f} '
                       f'software={point[4]-software} nearby_FB_contacts={contacts} lifts={up}{rate}')
        old = point + (p['contact_frames'], p['hid_up'])


def quiet_windows(rows):
    """Bound low-change intervals by two CAD latches on the same device clock.

    A DVFS peak covers the time since its preceding report, which may be
    minutes earlier. Exclude the first and any partial window at each edge.
    """
    prior = last = None
    series = []
    for _, p in rows:
        if p is not None and 'critical_id' not in p:
            continue
        event = p['critical_id'] if p else None
        msg = p.get('display_mark', '') if p else ''
        if event is None or last is None or event != last + 1 or msg.startswith(RESTART):
            prior = None
            series.clear()
        last = event
        perf = p.get('perf_mark', '') if p else ''
        if prior and perf.startswith('MARK DVFS '):
            window = watch['dvfs_window'](perf)
            if not window or (series and window[0] < series[-1][0] + 10000):
                series.clear()
            if window:
                series.append(window)
        cad_hz,msg=cadence_line(msg)
        if not msg.startswith('MARK DPU CAD '):
            continue
        prev, windows, prior, series = prior, series, None, []
        hit = CAD.fullmatch(msg)
        if not hit:
            continue
        values = tuple(int(x,16) for x in hit.groups())
        ms, ac, flips, _, _, _, slow, wait, a4 = values
        if (not ms or not flips or slow > flips or wait > ms
                or max(ac,a4) == 0xffffffff):
            continue
        prior = values,cad_hz
        if not prev or prev[1]!=cad_hz:
            continue
        prev=prev[0]
        delta = [x-y for x,y in zip(values,prev)]
        dt, n, f, _, _, _, late, cost, extra = delta
        if (not 15000 <= dt <= 180000 or not 0 < 1000*f <= dt
                or min(delta) < 0 or late > f or cost > dt + 1
                or not 0 < min(n,extra) <= max(n,extra) <= dt or abs(n-extra) > 2):
            continue
        peaks = [w for before,w in zip(windows,windows[1:])
                 if prev[0] <= before[0] < w[0] <= ms and w[-1]]
        temps = [w[-1]/10 for w in peaks]
        span = f'{min(temps):.1f}..{max(temps):.1f}' if temps else 'n/a'
        yield (f'QUIET ms={prev[0]}..{ms} latches={f} INTF1_ac/s={1000*n/dt:.2f} '
               f'INTF1_a4/s={1000*extra/dt:.2f} DVFS_windows={len(peaks)} '
               f'samples={sum(w[1] for w in peaks)} TSENS_peaks_C={span}')


def power_windows(rows):
    """Compare adjacent complete USB cycles. Report only stationary intervals.

    FE and FF bound the display time. Client GPU, touch and MCQ are sampled
    in different slots of the same cycles. F1 is a cached worker observation.
    Never interpolate new temperature values across a gap or quiet period.
    """
    group = {}
    prior = prev_seq = None
    for t, p in rows:
        if not p or prev_seq is None or p['seq'] != prev_seq + 1:
            group.clear()
            prior = None
        prev_seq = p['seq'] if p else None
        if p is None:
            continue
        slot = p['seq'] % 128
        if slot == 14:
            group.clear()
        if slot not in (14, 15, 16, 36, 100, 120):
            continue
        group[slot] = p
        if slot != 120 or len(group) != 6:
            continue
        fe, ff, gpu, hid, perf, disk = (group[i] for i in (14, 15, 16, 36, 100, 120))
        old, prior = prior, None
        if (not watch['valid_perf'](perf) or not watch['counters'](perf, ('perf_sets',))
                or ff.get('clock_hz') != 19200000 or not watch['counters'](ff, ('mach_ms',))
                or fe.get('dpu_lost') != 0 or fe.get('dpu_boot_returns') != 0
                or hid.get('hid_paired') != 1 or hid.get('active_contacts') != 0
                or hid.get('hid_errors') != 0 or disk.get('mcq_error') != 0
                or disk.get('storage_fault') != 0):
            continue
        fields = ((fe, ('dpu_latches', 'sync_edges')), (gpu, ('gpu_submissions',)),
                  (hid, ('contact_frames', 'hid_up')), (disk, ('commands',)))
        points = [watch['counters'](s, names) for s, names in fields]
        if not all(points):
            continue
        counters = tuple(n for ns in points for n in ns)
        ms = ff['mach_ms']
        prior = (ms, counters, perf['perf_sets'], t)
        if not old:
            continue
        start, before, sets, host = old
        dt = ms-start
        if not (0 < dt <= 20000 and 0 < t-host <= 20 and sets <= perf['perf_sets']):
            continue
        delta = tuple(b-a for a, b in zip(before, counters))
        if min(delta) < 0 or any(delta[:5]):
            continue
        yield (f'STILL ms={start}..{ms} commands={delta[5]} sets={perf["perf_sets"]-sets} '
               f'cpu_khz={perf["cpu0_khz"]}/{perf["cpu1_khz"]} '
               f'last_TSENS_C={perf["peak_deci_c"]/10:.1f}')


def runtime(rows):
    """Compare only the same presenter's cumulative device counters."""
    last = prior = None
    for _, p in rows:
        if p is not None and 'critical_id' not in p:
            continue
        event = p['critical_id'] if p else None
        msg = p.get('display_mark', '') if p else ''
        if last is None or event is None or event != last + 1 or msg.startswith(RESTART):
            prior = None
        last = event
        if cancel := CANCEL.fullmatch(msg):
            yield (f'CANCEL pending={cancel[1]} transferred={cancel[2]} '
                   f'validated={cancel[3]} deferred={cancel[4]}')
            continue
        if switch := DFPS.fullmatch(msg):
            prior = None
            phase = switch[1]
            a,b,c = (int(word,16) for word in switch.groups()[1:])
            if phase=='OK' and a in PANEL_RATES and b in PANEL_RATES and a!=b and c:
                yield f'DFPS TE confirmed {a}->{b} Hz change={c}'
            elif phase=='REST' and a in PANEL_RATES:
                yield f'DFPS TE restored {a} Hz changes={b} failures={c}'
            elif phase=='BACK' and b<=15 and c in PANEL_RATES:
                yield f'DFPS failure=0x{a:x} packets={b} prior={c} Hz'
            continue
        if sample := IDLE.fullmatch(msg):
            state,x,y=(int(word,16) for word in sample.groups())
            if (state==60 and 24<=x<=90) or (state==55 and 33<=x<=123):
                div=3 if state==55 else 2
                ac,a4=y>>16,y&65535
                if max(abs(ac*div-x),abs(a4*div-x))<=div+1 and abs(ac-a4)<=1:
                    yield f'IDLERATE low TE_periods={x} INTF1_ac={ac} INTF1_a4={a4}'
            elif state in (120,165) and y==0x80000001:
                yield f'IDLERATE resume idle_ms={x} register=0x{y:08x}'
            elif not state:
                yield f'IDLERATE disabled first={x} second={y}'
            continue
        if probe := AUTO.fullmatch(msg):
            code, x, y = (int(word, 16) for word in probe.groups()[1:])
            if probe[1] == 'COUNT' and code < len(PHASES):
                expected = 6 if code in (0, 3) else 12
                valid = abs(x-expected) <= 1 and abs(y-expected) <= 1
                yield (f'AUTOCOUNT phase={PHASES[code]} TE_periods=12 INTF1_ac={x} INTF1_a4={y} '
                       f'counts_in_range={int(valid)}')
            elif probe[1] == 'RESULT' and code < len(OUTCOMES):
                config = 'unavailable' if x == 0xffffffff else f'0x{x:08x}'
                yield (f'AUTORESULT driver={OUTCOMES[code]} register={config} selected_TE_Hz={y} '
                       'interface probe only, no desktop FPS measurement')
            continue
        if regs := INTF.fullmatch(msg):
            yield 'INTF1 readback +2b4/+04/+288 ' + '/'.join(regs.groups())
        cad_hz,msg=cadence_line(msg)
        if not msg.startswith('MARK DPU CAD '):
            continue
        hit = CAD.fullmatch(msg)
        if not hit:
            prior = None
            continue
        values = tuple(int(x,16) for x in hit.groups())
        ms, frames, flips, short, long, other, slow, wait, aux = values
        if not ms or not flips or frames == 0xffffffff or slow > flips or wait > ms:
            prior = None
            continue
        prev, prior = prior, (values,cad_hz)
        if not prev or prev[1]!=cad_hz:
            continue
        prev=prev[0]
        dt, n, f, s, l, u, late, cost, extra = (x-y for x,y in zip(values,prev))
        if (not 4000 <= dt <= 30000 or min(n,s,l,u,late,cost) < 0 or f <= 0
                or late > f or n > dt or cost > dt + 1):
            continue
        alternative = (f'{1000*extra/dt:.2f}' if 0 <= extra <= dt
                       and max(prev[8],aux) != 0xffffffff else 'n/a')
        short_ms,limit=f'{1000/cad_hz:.2f}',f'{2000/cad_hz:.2f}'
        bins=f'{short_ms}/16.67/other_ms' if cad_hz!=60 else '16.67/reserved/other_ms'
        yield (f'CAD ms={prev[0]}..{ms} observed_TE_intervals_{bins}={s}/{l}/{u} '
               f'INTF1_ac/s={1000*n/dt:.2f} INTF1_a4/s={alternative} '
               f'latches={f} latches/s={1000*f/dt:.2f} mean_program_to_confirm_ms~{cost/f:.2f} '
               f'confirm_ge{limit}ms={late}')


def direct_sample(pair, msg):
    hit = MISS.fullmatch(msg)
    if not hit or pair is None:
        return None
    ms,seen,queued,confirmed,evict,reuse = pair
    same,*rejects = (int(x,16) for x in hit.groups())
    if (ms!=same or not seen or not confirmed<=queued<=seen or
            max(evict,reuse)>seen or queued+sum(rejects)!=seen):
        return None
    return (*pair,*rejects)


def flow_window(msg):
    hit=FLOW.fullmatch(msg)
    if not hit:return None
    values=tuple(int(x,16) for x in hit.groups()[:13])
    start,end,n,hz,gap,wait,work,latch,ready,deep,pairs,reuse,slow=values
    dt=end-start
    # Endpoints and means are rounded down to ms and us, respectively.
    residual=dt*1000-n*(gap+wait+work+latch)
    if (not start or not 4000<=dt<=4501 or not 8<=n<=4096 or hz not in PANEL_RATES
            or n*1000>hz*dt+2*1000 or max(ready,deep,pairs,slow)>n or reuse>pairs
            or not -1000<=residual<=1000+4*n or slow*50>dt+1):
        return None
    if hit[14]:
        over20,over33,peak=(int(x,16) for x in hit.groups()[13:16])
        if not (slow<=over33<=over20<=n and 0<peak<=500000):return None
        if bool(over20)!=(peak>=20000) or bool(slow)!=(peak>=50000):return None
        if (over33 and peak<33333) or (not over33 and peak>33333):return None
        if hit[17] is not None:
            direct=int(hit[17],16)
            # A run can start after the previous window or any snapshot.
            if not pairs<=direct<=n or direct-pairs>n-direct+1:return None
            if hit[18] is not None and int(hit[18],16)>n:return None
            if hit[19] is not None:
                fast,run=int(hit[19],16),int(hit[20],16)
                if not run<=fast<=n-over20 or fast>run*(1+n-fast):return None
                if fast==n and (run!=n or peak>10000 or dt>10*n+1):return None
                if fast<n and peak<10000:return None
    return values


def frame_tail(msg):
    hit=FLOW.fullmatch(msg)
    if not hit or hit[14] is None:return ''
    over20,over33,peak=(int(x,16) for x in hit.groups()[13:16])
    detail=f' ge20ms={over20} gt_two_60Hz_periods={over33} longest_ms={peak/1000:.3f}'
    if hit[17] is not None:
        n,direct=int(hit[3],16),int(hit[17],16)
        detail+=f' direct={direct} A2D={n-direct}'
        if hit[18] is not None:
            bgra=int(hit[18],16)
            detail+=f' BGRA8={bgra} RGBA16F={n-bgra}'
            if hit[19] is not None:
                detail+=f' le10ms={int(hit[19],16)}/{n} longest_le10ms_run={int(hit[20],16)}'
    return detail


def valid_load(window, values):
    start,end,n,edges,_,flags,*_=values
    if len(values)>10:
        jobs=sum(values[10:14])
        if len(values) not in (15,16) or not 0<jobs<=65535 or values[14]>jobs:return False
        if len(values)==16 and values[15]>jobs+3:return False
    return (window is not None and (start,end,n)==window[:3] and flags<=3 and
            edges<=200*(end-start)/1000+2)


def vote_detail(values):
    if len(values)==10:return ''
    base,light,touch,unknown,retry=values[10:15]
    return (f' GPU_jobs_by_ack_level_3_7_11_other={base}/{light}/{touch}/{unknown}'
            f' vote_retry_wakes={retry}'+
            (f' async_client_submits={values[15]}' if len(values)==16 else ''))


def valid_counts(values):
    _,_,_,issued,done,_,wall,submit,wait,_,join,lock=values
    return abs(issued-done)<=3 and max(wall,submit,wait,join,lock)<=1000000


def valid_async(window, values):
    return window is not None and values[:3]==window[:3] and valid_counts(values)


def hfi_detail(msg,done):
    _,sep,fields=msg.partition(' i')
    if not sep:return ''
    edges,before,after,woken=(int(x,16) for x in fields.split('/'))
    if not 0<edges<=done or woken>edges or before+after>1000000:return ''
    return (f' matched_HFI={edges} directly_woken={woken} per_edge_us '
            f'arm_to_IRQ={before} IRQ_to_verified={after}')


def rate_hint(current,msg):
    # LOAD, RUN and ASYNC do not encode a refresh rate. Older captures
    # never exceed 120 Hz. Use the last confirmed rate for newer builds.
    if switch := DFPS.fullmatch(msg):
        # Sending the request alone says nothing about the actual TE rate.
        a,b,c = (int(word,16) for word in switch.groups()[1:])
        if switch[1]=='OK' and a in PANEL_RATES and b in PANEL_RATES and a!=b and c:return b
        if switch[1]=='REST' and a in PANEL_RATES:return a
        return current
    if msg.startswith('MARK DPU RATE '):
        return {'MARK DPU RATE 3c 0 0':60,'MARK DPU RATE a5 0 0':165}.get(msg,120)
    if msg.startswith(('MARK DPU HERTZ ','MARK DPU RATEBACK ','MARK DPU HIGHBACK ')):return 120
    if msg=='MARK DPU AUTORESULT 2 80000001 a5':return 165
    hz,normalized=cadence_line(msg)
    if hz and CAD.fullmatch(normalized):return hz
    if msg.startswith('MARK DPU FLOW ') and (window:=flow_window(msg)):return window[3]
    return current


def hfi_windows(rows):
    """Independent per-message edge timing survives a lost LOAD packet."""
    limit=120
    for _,packet in rows:
        msg=(packet or {}).get('display_mark','')
        limit=rate_hint(limit,msg)
        if ' i' not in msg or not (hit:=ASYNC.fullmatch(msg)):continue
        v=tuple(int(x,16) for x in hit.groups())
        a,b,n,issued,done=v[:5]
        if not (a and 4000<=b-a<=4501 and 8<=n<=4096 and n*1000<=limit*(b-a)+2000
                and valid_counts(v)):continue
        detail=hfi_detail(msg,done)
        if detail:
            yield (f'HFI ms={a}..{b} n={n} latches/s={1000*n/(b-a):.2f} issued={issued} '
                   f'done={done} per_frame_us issue_to_observed={v[6]} WS_wait={v[8]}'+detail)


def edge_windows(rows):
    """Show submission-site samples and complete frame windows on the same device clock."""
    prev=report=seq=hint=emitted=None
    frames=[]
    for _,p in rows:
        if p is not None and 'critical_id' not in p:continue
        event=p.get('critical_id') if p else None
        if event is None or seq is None or event!=seq+1:
            prev=report=hint=None
            frames.clear()
        seq=event
        if event is None:continue
        msg=p.get('perf_mark','')
        if msg in ('MARK GMU QUIET entered','MARK GMU QUIET left','MARK GMU QUIET denied'):
            yield msg[5:]
        if flow:=flow_window(p.get('display_mark','')):
            if report and flow[0]>=report[0] and (not frames or flow[0]>=frames[-1][1]):
                frames.append(flow)
        if msg.startswith('MARK DVFS '):
            prev,report,hint=report,watch['dvfs_window'](msg),None
            if not (prev and report and report[0]-prev[0]>=10000):
                prev=None
                frames.clear()
            else:
                frames[:]=[f for f in frames if f[0]>=prev[0]]
            continue
        if m:=re.fullmatch(r'MARK DAILY EDGE (\d{1,10}) ([0-7]) (\d{1,10})',msg):
            active,bits,n=map(int,m.groups())
            if report and n==report[1] and active<=n:
                hint=(active,bits)
            continue
        if not (m:=re.fullmatch(r'MARK EDGE CPU ms=(\d{1,10}) ws=(\d{1,10})/(\d{1,10}) client=(\d{1,10})/(\d{1,10})',msg)):
            continue
        end,we,wp,ce,cp=map(int,m.groups())
        if not (0<end<=0xffffffff and 0<max(we,wp,ce,cp)<=0xffffffff):continue
        if emitted is not None and end<=emitted:continue
        if report and end!=report[0]:continue
        emitted=end
        prefix=str(prev[0]) if prev else '?'
        desc=f'EDGE ms={prefix}..{end} WS_E/P={we}/{wp} client_E/P={ce}/{cp}'
        # A dropped DVFS packet must not erase the CPU record's own timestamp.
        # Leave the beginning, policy, temperature and associated frames unknown.
        if not report:
            yield desc
            continue
        if hint:
            active,bits=hint
            desc+=f' active_samples={active}/{report[1]} prefer={bits&1} busy={(bits>>1)&1} avoid_spill={bits>>2}'
        if report[-1]:desc+=f' TSENS_peak_C={report[-1]/10:.1f}'
        yield desc
        for a,b,n,_,*rest in frames:
            if prev and prev[0]<=a and b<=end:
                yield f'  FLOW ms={a}..{b} n={n} latches/s={n*1000/(b-a):.2f} ge50ms={rest[-1]}'
        frames.clear()
        hint=None


def paired(rows):
    """Keep only consecutive FLOW / LOAD / ASYNC records with identical endpoints."""
    window=loaded=last=None
    pending=None
    for _,packet in rows:
        if packet is not None and 'critical_id' not in packet:continue
        event=packet.get('critical_id') if packet else None
        # Optional RUN is generated immediately after ASYNC. A missing
        # fourth record must never discard the original three.
        if pending is not None:
            extra=''
            if event is not None and event==last+1:
                marker=packet.get('display_mark','')
                timing=gpu_run(marker,hz)
                if timing and marker.split()[3:6]==[f'{v:x}' for v in (a,b,n)]:
                    extra=' '+timing.split(' ',3)[-1]
            yield pending+extra
            pending=None
        if event is None or last is None or event!=last+1:
            window=loaded=None
        last=event
        if event is None:continue
        msg=packet.get('display_mark','')
        if msg.startswith('MARK DPU FLOW '):
            window,loaded=flow_window(msg),None
            tail=frame_tail(msg) if window else ''
            continue
        if window and not loaded and (match:=LOAD.fullmatch(msg)):
            values=tuple(int(x,16) for x in match.groups() if x is not None)
            if valid_load(window,values):
                loaded=values
                continue
        if loaded and (match:=ASYNC.fullmatch(msg)):
            values=tuple(int(x,16) for x in match.groups())
            if valid_async(window,values):
                a,b,n,hz,gap,queue,work,latch,ready,deep,pairs,reuse,slow=window
                _,_,_,issued,done,_,wall,submit,wait,_,_,lock=values
                pending=(f'PAIR ms={a}..{b} n={n} latches/s={n*1000/(b-a):.2f} panel_Hz={hz} '
                       f'to_validation={gap} to_source_start={queue} source_to_program={work} '
                       f'program_to_confirm={latch} ready={ready} backlog={deep} same_backing={reuse}/{pairs} '
                       f'ge50ms={slow} WS_submits={loaded[4]} issued={issued} done={done} '
                       f'issue_to_observed={wall} WS_submit={submit} WS_wait={wait} WS_lock={lock}'+
                       hfi_detail(msg,done)+vote_detail(loaded)+tail)
        window=loaded=None
    if pending is not None:yield pending


def budgets(rows):
    """Join adjacent device windows only. Never extrapolate missing frames."""
    def report(seq):
        start,end,hz=seq[0][0],seq[-1][1],seq[0][3]
        n=sum(v[2] for v in seq)
        costs=[sum(v[2]*v[k] for v in seq)/n for k in range(4,8)]
        ready=sum(v[8] for v in seq)
        slow=sum(v[-1] for v in seq)
        return (f'BUDGET ms={start}..{end} windows={len(seq)} n={n} latches/s={1000*n/(end-start):.2f} '
                f'target_Hz={hz} frame_us={(end-start)*1000/n:.1f} budget_us={1000000/hz:.1f} '
                f'weighted_mean_us to_validation={costs[0]:.1f} to_source_start={costs[1]:.1f} source_to_program={costs[2]:.1f} '
                f'latch={costs[3]:.1f} ready_pct={100*ready/n:.1f} intervals_ge50ms={slow}')
    seq=[]
    last=None
    for _,p in rows:
        if p is not None and 'critical_id' not in p:
            continue
        event=p['critical_id'] if p else None
        if seq and (event is None or last is None or event!=last+1):
            yield report(seq)
            seq=[]
        last=event
        msg=p.get('display_mark','') if p else ''
        if not msg.startswith(('MARK DPU FLOW ',*RESTART)):continue
        nxt=flow_window(msg)
        if seq and (not nxt or seq[-1][1]!=nxt[0] or seq[-1][3]!=nxt[3]):
            yield report(seq)
            seq=[]
        if nxt:seq.append(nxt)
    if seq:yield report(seq)

def phases(rows):
    """Per-frame costs, complete confirmation intervals and concurrent GPU work."""
    last = slip_at = previous = pace = flow = lease = load_window = async_window = pressure_window = None
    flow_win = None
    for _, p in rows:
        if p is not None and 'critical_id' not in p:
            continue
        event = p['critical_id'] if p else None
        msg = p.get('display_mark', '') if p else ''
        if event is None or last is None or event != last + 1 or msg.startswith(RESTART):
            previous = pace = flow = lease = load_window = async_window = pressure_window = None
            flow_win = None
        last = event
        prior_flow,flow=flow,None
        pair,lease = lease,None
        just_loaded,load_window = load_window,None
        just_async,async_window = async_window,None
        pressure,pressure_window = pressure_window,None
        # One SLIP snapshot follows its own PACE. The average is a
        # smoothed estimate, not the sum of the confirmation intervals.
        paired_at,slip_at=slip_at,None
        if msg.startswith('MARK DPU SLIP '):
            hit=SLIP.fullmatch(msg)
            if hit and pace and event==paired_at:
                ms,n,us,adjusted,stalled=(int(x,16) for x in hit.groups())
                if ms==pace[0] and n and us<=2000 and max(n+stalled,adjusted)<=sum(pace[1:]):
                    yield (f'SLIP ms={ms} samples={n} timer_late_ewma_us={us} '
                           f'adjusted={adjusted} late_over_2ms={stalled}')
            continue
        if msg.startswith('MARK DPU PACE '):
            prior,pace=pace,None
            hit=PACE.fullmatch(msg)
            if not hit:continue
            pace=tuple(int(x,16) for x in hit.groups())
            slip_at=event+1
            if not prior:continue
            dt,short,regular,long=(x-y for x,y in zip(pace,prior))
            if min(short,regular,long)<0 or not 4000<=dt<=30000 or short+regular+long>4*dt:continue
            yield (f'PACE ms={prior[0]}..{pace[0]} short={short} regular={regular} long={long} '
                   'eligible timer requests only')
            continue
        if msg.startswith('MARK WAKE WS '):
            mark = WAKE.get(msg.removeprefix('MARK WAKE WS '))
            if mark:
                yield 'WAKE ' + mark
            continue
        if hit := re.fullmatch(r'MARK DPU (IRQINIT|IRQSKIP|IRQ)' + r' ([0-9a-f]{1,8})'*3,msg):
            kind = hit[1]
            a,b,c = (int(x,16) for x in hit.groups()[1:])
            if kind=='IRQINIT':
                yield f'IRQ attach=0x{a:x} readback=0x{b:x} RD_PTR_line={c}'
            elif kind=='IRQSKIP':
                yield f'IRQ fallback GIC=0x{a:x} enable=0x{b:x} RD_PTR_line={c}'
            else:
                yield f'IRQ flips_armed={a} RD_PTR_events={b} stray={c}'
            continue
        if hit := ROTATE.fullmatch(msg):
            ms,private,direct,full=(int(x,16) for x in hit.groups())
            total=private+direct
            if 0 < total <= ms and full<=total:
                yield (f'ROTATE ms={ms} totals GPU_copy={private} direct={direct} '
                       f'paired={total-full} full_confirmation={full}')
            continue
        if hit := SPAN.fullmatch(msg):
            a,b,n,k,two,early,issue,observed,validated,check,tail = (int(x,16) for x in hit.groups())
            if (just_async is None or (a,b,n)!=just_async[:3] or k+early>n or two>k or
                    (not k and issue+observed+validated) or max(check,tail)>just_async[4] or
                    (issue+observed+validated)*k>(just_async[3]+1)*n):
                continue
            yield (f'SPAN ms={a}..{b} n={n} matched={k} two_jobs={two} overlapped={early} '
                   f'matched_us prior_confirm_to_issue={issue} first_issue_to_last_observed={observed} '
                   f'observed_to_validation={validated} all_frames_us poll_wall={check} '
                   f'last_check_bound={tail} (correlation only, do not add to FLOW)')
            continue
        if hit := ROUTE.fullmatch(msg):
            kind = hit[1]
            a,b,c = (int(x,16) for x in hit.groups()[1:])
            if kind=='STABLE':
                if a and 0 < b-a <= 8:
                    yield f'DIRECT disabled prior_flip={a} flip={b} interface_count={c}'
            elif a and b<=a and c:
                route = 'private' if kind=='PRIVATE' else 'resumed'
                yield f'DIRECT {route} flip={a} confirmed={b} fallback_id={c}'
            continue
        if hit := SYNC2.fullmatch(msg):
            workers,attempt,baseline,cost,helper,left,ok=(int(x,16) for x in hit.groups())
            chunks=4 if workers==4 else 102
            if not attempt or not 8000<=baseline<50000 or helper>chunks or left>30 or ok>1:
                continue
            yield (f'SYNC{workers} attempt={attempt} prior_two_mean_us={baseline/2:.1f} '
                   f'joined_us={cost} helper_chunks={helper}/{chunks} remaining={left} covered={ok}')
            continue
        if hit := PRESSURE.fullmatch(msg):
            a,b,n,matched,renewed,requests=(int(x,16) for x in hit.groups())
            if (not pressure or (a,b,n)!=pressure[:3] or renewed>matched or matched>n or
                    not (requests or matched) or requests>b-a+1):
                continue
            yield (f'PRESSURE ms={a}..{b} n={n} slow_gpu_wait={matched} '
                   f'window_renewals={renewed} higher_target_samples={requests}')
            continue
        if hit := YIELD.fullmatch(msg):
            a,b,n,checks,sleeps,timeouts,us=(int(x,16) for x in hit.groups()[:7])
            if (not just_async or (a,b,n)!=just_async[:3] or not checks or
                    timeouts>sleeps or sleeps>checks or (not sleeps and us) or us>1000000):
                continue
            pressure_window=just_async
            detail=''
            if hit[8]:
                idle,pending,done,failed=(int(x,16) for x in hit[8].split('/'))
                detail=(f' worker_idle={idle} worker_pending={pending} '
                        f'worker_retired={done} worker_failed={failed}')
            yield (f'YIELD ms={a}..{b} n={n} WS_pending_checks={checks} '
                   f'sleeps={sleeps} slice_expiries={timeouts} waited_us_per_frame={us} '
                   '(includes reacquiring the lock, overlaps WS_wait)' + detail)
            continue
        if hit := ASYNC.fullmatch(msg):
            values=tuple(int(x,16) for x in hit.groups())
            if not valid_async(just_loaded,values):continue
            start,end,n,issued,done,busy,wall,submit,wait,calls,join,lock=values
            async_window=pressure_window=just_loaded
            yield (f'ASYNC ms={start}..{end} n={n} issued={issued} done={done} joins={busy} '
                   f'wait_calls={calls} per_frame_us issue_to_observed={wall} WS_submit={submit} '
                   f'WS_wait={wait} join={join} WS_lock={lock} (overlap, do not add)')
            continue
        if msg.startswith('MARK DPU PASS '):
            hit = PASS.fullmatch(msg)
            if hit:
                lease = tuple(int(x,16) for x in hit.groups())
            continue
        if msg.startswith('MARK DPU MISS '):
            sample = direct_sample(pair,msg)
            if not sample:
                continue
            ms,seen,queued,confirmed,evict,reuse,*rejects = sample
            labels = ('no_writer','cacheable','layout','in_flight','changed','alias','lock','route','warm')
            yield (f'DIRECT ms={ms} totals attempted={seen} queued={queued} confirmed={confirmed} '
                   f'evictions={evict} mapping_reuse={reuse} fallback ' +
                   ' '.join(f'{k}={v}' for k,v in zip(labels,rejects)))
            continue
        if msg=='MARK DPU EVICT_FAIL':
            yield 'DIRECT failed to evacuate a borrowed frame, attempted boot scanout'
            continue
        if msg.startswith('MARK DPU FLOW '):
            flow = None
            values=flow_window(msg)
            if not values:continue
            start,end,n,hz,gap,wait,work,latch,ready,deep,pairs,reuse,slow=values
            dt = end-start
            flow = start,end,n,gap,latch
            flow_win = (start,end,n)
            yield (f'FLOW ms={start}..{end} n={n} latches/s={n*1000/dt:.2f} target_Hz={hz} '
                   f'mean_us to_validation={gap} to_source_start={wait} source_to_program={work} '
                   f'program_to_confirm={latch} already_validated={ready} extra_validated={deep} '
                   f'same_backing_hint={reuse}/{pairs} intervals_ge50ms={slow}'+frame_tail(msg))
            continue
        if msg.startswith('MARK DPU LOAD '):
            hit = LOAD.fullmatch(msg)
            if not hit:continue
            values=tuple(int(x,16) for x in hit.groups() if x is not None)
            if not valid_load(prior_flow,values):continue
            start,end,n,edges,ws,flags,us,kib,submit,complete=values[:10]
            load_window=prior_flow
            yield (f'LOAD ms={start}..{end} n={n} sync_edges/s={edges*1000/(end-start):.2f} '
                   f'WS_submits={ws} io_coherent={flags&1} owned_requested={flags>>1} '
                   f'GPU_all_jobs cache_us={us} maintained_KiB={kib} submit_KiB={submit} '
                   f'completion_KiB={complete} (concurrent, do not add to FLOW)'+vote_detail(values))
            continue
        if hit := OBS3.fullmatch(msg):
            a,b,n,s,subs,complete,asub,ssub,acom,scomp = (int(x,16) for x in hit.groups())
            if flow_win!=(a,b,n) or s>1 or complete>subs: continue
            yield (f'OBS3 ms={a}..{b} n={n} client={"ws" if s else "all"} submissions={subs} '
                   f'complete_manifests={complete} submit_kib={asub} scoped_submit_kib={ssub} '
                   f'complete_kib={acom} scoped_complete_kib={scomp} (all GPU jobs, do not add to FLOW)')
            continue
        if hit := OBS3R.fullmatch(msg):
            a,b,n,s,*r = (int(x,16) for x in hit.groups())
            if flow_win!=(a,b,n) or s>1 or not any(r): continue
            names=('no_manifest','unbound','wire1','wire2','wire3','trunc','alias','wire7','invalid_handle')
            yield (f'OBS3R ms={a}..{b} n={n} client={"ws" if s else "all"} fallback_counts '
                   + ' '.join(f'{name}={v}' for name,v in zip(names,r)))
            continue
        if hit := KIND.fullmatch(msg):
            a,b,n,*k = (int(x,16) for x in hit.groups())
            if flow_win!=(a,b,n): continue
            names=('driver','wc','cached','kernel','import_ro','import_rw','import_nc')
            yield (f'KIND ms={a}..{b} n={n} cleaned_kib '
                   + ' '.join(f'{name}={v}' for name,v in zip(names,k)))
            continue
        if hit := WALK.fullmatch(msg):
            a,b,n,*w = (int(x,16) for x in hit.groups())
            if flow_win!=(a,b,n): continue
            names=('submissions','visited','held','completions','comp_visited')
            yield (f'WALK ms={a}..{b} n={n} ' + ' '.join(f'{name}={v}' for name,v in zip(names,w)))
            continue
        if msg.startswith('MARK DPU HOLD_FAIL '):
            yield 'PIPE previous buffer guard failed, check rollback before comparing FPS'
        if hit := COST.fullmatch(msg):
            start,end,path,w,h,stride,n,*us = (int(x,16) for x in hit.groups()[:14])
            view=''
            if hit[15] is not None:
                reused=int(hit[15],16)
                if path!=13 or reused>n:continue
                view=f' same_read_map={reused}/{n}'
            if (path not in (0,1,2,3,4,5,9,13) or not 4000 <= end-start <= 30000 or
                    (path==4 and (w,h,stride)!=(1440,2304,5760)) or
                    (path & 8 and (w,h,stride)!=(1440,2304,11520)) or
                    not 8 <= n <= 4096 or not 0 < w <= 16384 or not 0 < h <= 16384 or
                    not w*(8 if path & 1 else 4) <= stride <= 0xfffff or max(us)>0xfffff):
                continue
            fmt = 'FP16' if path & 1 else 'BGRA'
            route = 'scaled' if path & 2 else 'full'
            tail = 'recheck_and_program' if path & 4 else 'recheck'
            labels = ('map','global_wait','source_check','flush','slot','copy',tail)
            yield (f'COST ms={start}..{end} n={n} source_rect={w}x{h} stride={stride} '
                   f'{fmt} {route} async={int(bool(path & 4))} sync={"region" if path & 8 else "page"} mean_us ' +
                   ' '.join(f'{name}={duration}' for name,duration in zip(labels,us))+view)
        if not msg.startswith('MARK DPU PIPE '):
            continue
        hit = PIPE.fullmatch(msg)
        if not hit:
            previous = None
            continue
        values = tuple(int(x,16) for x in hit.groups())
        ms,tries,armed,accepted,waits,delay,failed = values
        if not ms or not waits <= accepted <= armed <= tries or delay > ms or failed:
            previous = None
            continue
        prior,previous = previous,values
        if not prior:
            continue
        dt,tries,armed,accepted,waits,delay,_ = (x-y for x,y in zip(values,prior))
        # A guard on the last frame of one window may resolve in the next.
        if (not 4000 <= dt <= 30000 or not 0 <= accepted <= armed <= tries <= dt or
                not 0 <= waits <= accepted+1 or not 0 <= delay <= dt+51):
            continue
        yield (f'PIPE ms={prior[0]}..{ms} queued={tries} armed={armed} '
               f'paired_edges={accepted} next_slot_waits={waits} extra_wait_ms~{delay}')


def transfers(rows):
    """Pair sampled copies with a confirmed commit in the same critical FIFO."""
    last = pending = None
    for _, p in rows:
        if p is not None and 'critical_id' not in p:
            continue
        event = p['critical_id'] if p else None
        msg = p.get('display_mark', '') if p else ''
        if last is None or event is None or event != last+1 or msg.startswith(RESTART):
            pending = None
        last = event
        if msg.startswith('MARK ROWS '):
            pending = ROWS.fullmatch(msg)
        if not pending or not msg.startswith('MARK DPU PRESENT '):
            continue
        copy, pending = pending, None
        commit = PRESENT.fullmatch(msg)
        if not commit or commit[1] != copy[1] or not 0 < int(copy[1]) <= 257:
            continue
        elapsed = int(commit[2])
        timing = (f'COPY id={copy[1]} rows_us={int(copy[2])+int(copy[3])} '
                  f'present_us={elapsed}')
        if commit[3] is None:
            yield timing + ' synchronous'
            continue
        polls, first = int(commit[3]), int(commit[4])
        if 2 <= polls <= 56 and 0 < first <= elapsed:
            yield (timing + f' first_yield_us={first} polls={polls} '
                   f'yield_to_confirmation_us={elapsed-first}')
        elif first == 0 and 1 <= polls <= 56:
            yield timing + ' timer_drain'


def gpu_fields(msg,limit=120):
    """Validate Gen8 retirement counters before using either counts or timings."""
    if not msg.startswith('MARK DPU RUN '):return
    parts=msg[13:].split()
    if [v.count('/')+1 for v in parts]!=[1,1,1,2,3,2,2,2,1]:return
    fields=[v for part in parts for v in part.split('/')]
    if not all(re.fullmatch('[0-9a-f]{1,8}',v) for v in fields):return
    start,end,n,seen,valid,queue,run,tail,low,lrun,mid,mrun,high,hrun,khz=(int(v,16) for v in fields)
    if (not start or not 4000<=end-start<=4501 or not 8<=n<=4096 or
            n*1000>limit*(end-start)+2000 or not 0<seen<=65535 or
            not low+mid+high<=valid<=seen or bool(run)!=bool(valid) or
            queue+run+tail>19200000 or (not valid and (queue or tail))):return
    bins=((low,lrun),(mid,mrun),(high,hrun))
    if any(bool(k)!=bool(t) or t>19200000 for k,t in bins):return
    return start,end,n,seen,valid,queue,run,tail,bins,khz


def gpu_run(msg,limit=120):
    """Gen8 retired desktop jobs only. Mean durations are per job, not per frame."""
    fields=gpu_fields(msg,limit)
    if not fields:return
    start,end,n,seen,valid,queue,run,tail,bins,khz=fields
    prefix=(f'RUN ms={start}..{end} frames={n} WS_timed={valid}/{seen} '
            f'clock_kHz={khz}')
    if not valid:return prefix+' unavailable'
    # Only convert when the independent GMU and host intervals agree
    # over at least half a second. Keep the raw values for other clocks.
    calibrated=18240<=khz<=20160
    def scaled(t):return (t*5+48)//96 if calibrated else t
    return (prefix+(' mean_us' if calibrated else ' raw_ticks')+
            f' RB_to_SOP={scaled(queue)} SOP_to_EOP={scaled(run)} EOP_to_GMU={scaled(tail)}'+
            ''.join(f' {name}={k}@{scaled(t)}' for name,(k,t) in
                    zip(('ack_le422','ack646','ack902'),bins)))

def gpu_work(msg):
    """Every 128 WS submissions. Saturation is 511 for WORK, 2296 for WK19 and up."""
    pattern=r'MARK DPU (?:WORK|WK19|WK2[0-9]|WK3[01]) ([0-9a-f]{1,8})'+r' ([0-9a-f]{1,3})/([0-9a-f]{1,3})'*5
    extended=msg.startswith('MARK DPU WK31 ') and ' l' in msg
    if extended:pattern+=r' l([0-9a-f]{1,3})/([0-9a-f]{1,3})'
    routed=extended and ' r' in msg
    if routed:pattern+=r' r([0-9a-f]{1,3})/([0-9a-f]{1,3})'
    paired=extended and not routed and ' j' in msg
    if paired:pattern+=r' j([0-9a-f]{1,3})/([0-9a-f]{1,3})'
    compact=(paired or routed) and ' c' in msg
    if routed and not compact:return
    if compact:pattern+=r' c([0-9a-f]{1,3})'
    if not (m:=re.fullmatch(pattern,msg)):return
    ms,*counts=(int(v,16) for v in m.groups())
    if not ms or max(counts)>511:return
    names=('GMEM','SYSMEM','small_direct','post_direct','tiles_narrowed','nominal_MiB_saved',
           'fb_GMEM','fb_SYSMEM','large_FP16_GMEM','large_FP16_SYSMEM')
    grouped=msg.startswith('MARK DPU WK')
    if grouped:names=names[:2]+('color_direct','fb_direct')+names[4:]
    if msg.startswith(('MARK DPU WK25 ','MARK DPU WK26 ','MARK DPU WK27 ','MARK DPU WK28 ','MARK DPU WK29 ','MARK DPU WK30 ','MARK DPU WK31 ')):
        edges={'WK31':'prefix_edges','WK30':'prefix_edges','WK29':'prefix_edges','WK28':'prefix_edges','WK27':'prefix_edges','WK26':'mixed_edges'}.get(msg.split()[2],'large_fb_auto')
        names=names[:2]+('early_color','early_fetch','tiled_edges','tiled_clips',edges,
                         'large_FP16_fb_GMEM','large_FP16_GMEM','large_fb_barrier')
    elif msg.startswith('MARK DPU WK24 '):
        names=names[:2]+('early_color','early_fetch','discard_clip','large_fb_one','large_fb_tiled',
                         'large_FP16_fb_GMEM','large_FP16_GMEM','large_fb_barrier')
    elif msg.startswith('MARK DPU WK23 '):
        names=names[:2]+('unused_colors','fb_direct','slice_tiles','empty_tiles','fb_GMEM',
                         'large_FP16_fb_GMEM','large_FP16_GMEM','ordered_fetch_edges')
    elif msg.startswith('MARK DPU WK22 '):
        names=names[:4]+('slice_tiles','ccu_reuse','fb_GMEM','large_FP16_fb_GMEM',
                         'large_FP16_GMEM','wide_direct')
    elif msg.startswith('MARK DPU WK21 '):
        names=names[:4]+('slice_tiles','ccu_reuse')+names[6:]
    elif msg.startswith('MARK DPU WK20 '):
        names=names[:4]+('slice_tiles','slice_body_sites')+names[6:]
    if extended:names+=('disjoint_passes','tiles_skipped')
    if paired:names+=('adjacent_fetch','merged_fetch')
    if routed:names+=('sparse_fb_direct','large_FP16_4Mpix')
    if compact:names+=('compact_tiles',)
    def decoded(v):
        if grouped and v>=256:
            low=256+8*(v-256)
            return f'{low}+' if v==511 else f'{low}..{low+7}'
        return str(v)+('+' if v==511 else '')
    return (f'WORK end_ms={ms} interval_WS_submits=128'+
            ''.join(f' {key}={decoded(v)}' for key,v in zip(names,counts)))

def drag_fields(msg):
    m=DRAG.fullmatch(msg)
    if not m:return
    values=tuple(int(s,16) for s in m.groups() if s is not None)
    a,b,hz,n,us,short,late,peak,gap,wait,prep,confirm=values[:12]
    # Endpoints come from the whole FLOW window. The denominator
    # includes only the intervals bracketed by recent HID motion.
    residual=us-n*(gap+wait+prep+confirm)
    if (a and 4000<=b-a<=4501 and hz in PANEL_RATES and 8<=n<=4096 and
            0<us<=(b-a+1)*1000 and n*1000<=hz*(b-a)+2000 and
            short+late<=n and late*20000<=us and bool(late)==(peak>=20000) and
            0<peak<=min(us,500000) and n*(peak+1)>=us and 0<=residual<4*n):
        if len(values)>12:
            over,*means=values[12:]
            count=n-short
            if not (count and over<=count and 10000-4<sum(means)<=peak and
                    sum(means)*count<=us and
                    all(x*count<(y+1)*n for x,y in zip(means,values[8:12]))):return
        return values


def drag_slow(count,over,phases):
    if not count:return ''
    labels=('validation','wait','prepare','confirm')
    return (f' gt10ms={count} programmed_after_period={over}/{count} '+
            ' '.join(f'slow_{label}_us={value:.1f}' for label,value in zip(labels,phases)))


def drag_line(fields):
    a,b,hz,n,us,short,late,peak,gap,wait,prep,confirm=fields[:12]
    detail=drag_slow(n-short,fields[12],fields[13:]) if len(fields)>12 else ''
    return (f'DRAG ms={a}..{b} Hz={hz} moving_ms={us/1000:.3f} frames={n} '
           f'latches/s={1e6*n/us:.2f} le10ms={short}/{n} ge20ms={late} worst_ms={peak/1000:.3f} '
           f'validation_us={gap} wait_us={wait} prepare_us={prep} confirm_us={confirm}{detail}')


def drag_intervals(rows):
    """Count each contact interval once, grouped by actual mode."""
    groups={}
    for _,p in rows:
        if p and (fields:=drag_fields(p.get('display_mark',''))):
            groups.setdefault(fields[:2],set()).add(fields)
    keys=sorted(groups)
    last=bad=0
    totals={}
    ranges={}
    for i,(a,b) in enumerate(keys):
        conflict=a<last or (i+1<len(keys) and keys[i+1][0]<b)
        last=max(last,b)
        if conflict or len(groups[a,b])!=1:
            bad+=1
            continue
        fields,=groups[a,b]
        yield drag_line(fields)
        _,_,hz,n,us,short,late,peak,*phases=fields[:12]
        # Compare measured motion, not the full wall window or the panel rate.
        # Keep the original time range and denominator so a very short burst
        # cannot be mistaken for a sustained rate. Prefer longer ties.
        rate=1e6*n/us
        lo,hi=ranges.setdefault(hz,[(rate,us,a,b)]*2)
        if rate<lo[0] or (rate==lo[0] and us>lo[1]):ranges[hz][0]=(rate,us,a,b)
        if rate>hi[0] or (rate==hi[0] and us>hi[1]):ranges[hz][1]=(rate,us,a,b)
        sums=totals.setdefault(hz,[0]*16)
        for j,x in enumerate((1,n,us,short,late)):sums[j]+=x
        sums[5]=max(sums[5],peak)
        for j,x in enumerate(phases,6):sums[j]+=n*x
        if len(fields)>12:
            sums[10]+=n-short
            sums[11]+=fields[12]
            for j,x in enumerate(fields[13:],12):sums[j]+=(n-short)*x
    for hz,(windows,n,us,short,late,peak,*sums) in sorted(totals.items()):
        phases=' '.join(f'{k}_us={v/n:.1f}' for k,v in zip(('validation','wait','prepare','confirm'),sums))
        count,over,*slow=sums[4:]
        detail=drag_slow(count,over,[v/count for v in slow]) if count else ''
        extremes=' '.join(f'{label}_window_fps={rate:.2f} {label}_moving_ms={span/1000:.3f} {label}_ms={a}..{b}'
                          for label,(rate,span,a,b) in zip(('min','max'),ranges[hz]))
        yield (f'MOVING Hz={hz} windows={windows} moving_ms={us/1000:.3f} frames={n} latches/s={n*1e6/us:.2f} '
               f'le10ms={short}/{n} ge20ms={late} worst_ms={peak/1000:.3f} {phases}{detail} {extremes}')
    if bad:yield f'DRAG_EXCLUDED conflicted={bad}'


def click_fields(msg):
    if not (m:=CLICK.fullmatch(msg)):return
    v=tuple(int(s,16) for s in m.groups())
    up,hz,a,b,c,d,miss,us,x,y,z,w=v
    first=a+b+c+d
    worst=x+y+z+w
    if (up and hz in PANEL_RATES and 0<first and 0<worst and
            first+worst<=us<=250000 and us<=first+4+8*(worst+4) and
            miss<=8 and (worst>9996 if miss else worst<=10000) and us>=first+10000*miss):
        return v


def ca_fields(msg):
    pool=POOL_UPDATE.fullmatch(msg)
    timed=TIMED_UPDATE.fullmatch(msg)
    if timed:
        t=int(timed[1],16)
        digits=[TIMED_DIGITS[c] for c in timed[2][1:]]
        v=[]
        for i in range(0,len(digits),3):
            pair=digits[i]|(digits[i+1]<<6)|(digits[i+2]<<12)
            v.extend((pair&511,pair>>9))
        if v[24]!=511 and v[24]>v[0]+1:return
        first,due,last,last_due,requests=v[27:32]
        if requests:
            if first>last or last>v[0] or (requests==1 and (first,due)!=(last,last_due)):return
        elif any(i!=511 for i in v[27:31]):return
        if v[33]>v[2]:return
        if len(v)==42 and (v[40]>v[26] or ((v[40] or v[41]) and v[41]<8)):return
    elif pool:
        t,*chunks=(int(s,16) for s in pool.groups()[:5])
        if any(x>>54 for x in chunks):return
        v=[(x>>shift)&511 for x in chunks for shift in range(0,54,9)]
        if pool[6] is not None or pool[7] is not None:
            extra=int(pool[6] or pool[7],16)
            if extra>>(9 if pool[6] else 27):return
            gap_cpu=extra&511
            if gap_cpu!=511 and gap_cpu>v[0]+1:return
            v.append(gap_cpu)
            if pool[7] is not None:
                v.extend(((extra>>9)&511,(extra>>18)&511))
    else:
        if not (m:=UPDATE.fullmatch(msg)):return
        t,*v=(int(s,16) for s in m.groups()[:-1] if s is not None)
    if not t or max(v)>511 or sum(v[1:4])*250>t*125+124:return
    if len(v)>4:
        # The seven exclusive wall scopes and the main-thread clock are
        # separate views. Quantization of the clock may add a quarter ms.
        if v[1]!=511 and (sum(v[5:12])>v[1] or (v[4]!=511 and v[4]>v[1]+1)):return
        if v[12] and not v[13]&31:return
        if v[13]&448 and not v[13]&32:return
        if not (pool or timed) and m.groups()[-1] is not None:
            extra=m.groups()[-1]
            packed=int(extra[1:],16)
            bits=54 if extra[0]=='t' else 36
            if packed>>bits:return
            v.extend((packed>>shift)&511 for shift in range(0,bits,9))
        if len(v)>=18:
            if v[17]>v[11] or (v[14]&256 and not v[14]&64):return
            if len(v)>=20 and ((v[18] and not v[13]&31) or v[19]>v[1]):return
            if (pool or timed) and v[19]!=511:
                phases=v[22]+v[23]+sum(v[25:27])
                if phases>v[19]+1:return
    return t*125,tuple(v)


def ca_text(end,times,phase=''):
    def durations(samples):
        return '/'.join(str(x*250)+('+' if x==511 else '') for x in samples)
    text=(f'    CA {phase}end_us={end} gap/encode/drain/finish_us='+durations(times[:4]))
    if len(times)>4:
        cpu,*buckets,size,flags=times[4:14]
        # Upper bound on uninstrumented wall time (rounding down each scope).
        span=times[1]
        text+=f" main_cpu_us={cpu*250 if cpu<511 else 'NA'}"
        if span<511 and cpu<511:
            text+=f' off_cpu_est_us={max(span-cpu,0)*250}'
        text+=' resource/import/pipeline/encode/submit/wait/reset_us='+durations(buckets)
        if span<511:
            text+=f' other_wall_max_us={(span-sum(buckets)+1)*250}'
        text+=(f" single_resets={flags&31}{'+' if flags&31==31 else ''}"
               f" avoided_MiB={size/2:g}{'+' if size==511 else ''}"
               f" caw/async/blocked/rejected={flags>>5&1}/{flags>>6&1}/{flags>>7&1}/{flags>>8&1}")
        if len(times)>=18:
            mask,wc,regular,fill=times[14:18]
            names=('capture','present','wait','signal','shadow','segment','scheduled','error','offloadable')
            reasons=','.join(k for i,k in enumerate(names) if mask&(1<<i))
            text+=(f" submit_flags={reasons or 'none'} WC/regular_MiB="
                   +'/'.join(f"{n/2:g}{'+' if n==511 else ''}" for n in (wc,regular))
                   +f" reset_fill_us={durations([fill])}")
            if len(times)>=20:
                ready,alloc=times[18:20]
                text+=(f" ready_MiB={ready/2:g}{'+' if ready==511 else ''}"
                       f" texture_alloc_us={durations([alloc])}")
            if len(times)>=24:
                gpu,fresh,storage,mapping=times[20:24]
                text+=" gpu_reuse/new_MiB="+'/'.join(
                    f"{n/2:g}{'+' if n==511 else ''}" for n in (gpu,fresh))
                text+=" BO_alloc/GPU_map_us="+durations([storage,mapping])
            if len(times)>=25:
                gap,used=times[0],times[24]
                if used==511:
                    text+=" gap_main_cpu_us=unknown"
                else:
                    text+=f" gap_main_cpu_us={used*250}"
                    if gap!=511:
                        text+=f" gap_off_cpu_est_us={max(0,gap-used)*250}"
    if len(times)>=27:
        text+=" alloc_lock/CPU_map_us="+durations(times[25:27])
        if times[19]!=511:
            rest=max(0,times[19]-sum(times[22:24])-sum(times[25:27]))
            text+=f" alloc_other_max_us={rest*250}"
    if len(times)>=40:
        text+=f" wake_requests={times[31]}"
        if times[31]:
            text+=" first_ask/due/last_ask/due_from_previous_us="+"/".join(
                str(x*250) if x!=511 else 'NA' for x in times[27:31])
        text+=" drain_main_cpu/condition_us="+durations(times[32:34])
        text+=" drain_workers_plan/PM4/lock/cache+IB/ioctl/post_us="+durations(times[34:40])
        if len(times)==42:
            count=times[41]>>3
            layouts=[k for i,k in enumerate(('linear','tiled','UBWC')) if times[41]&(1<<i)]
            text+=f" CPU_view_us={durations(times[40:41])} CPU_views={count}"+('+' if count==63 else '')
            text+=" CPU_layouts="+('+'.join(layouts) or 'unknown')
    return text


def click_wait_fields(msg):
    bins=CLICK_BINS.fullmatch(msg)
    if bins:
        lift=int(bins[1],16)
        roles=[sum(TIMED_DIGITS[x]<<(6*j) for j,x in enumerate(bins[2][i:i+10]))
               for i in range(0,60,10)]
        if any(x>>57 for x in roles):return
    elif m:=CLICK_WAITS.fullmatch(msg):
        lift,*roles=(int(x,16) for x in m.groups())
    else:return
    if not lift or not any(x&0xffffffffff for x in roles):return
    values=[]
    for word in roles:
        span=word&1023
        end=word>>10&1023
        hint=word>>20&63
        result=word>>26&7
        clipped=word>>29&1
        ready=(word>>30)&1023
        if not (span<=end<=1000 and ready<=1000):return
        if (span and span<8) or (ready and ready<8) or (not span and word&0x3fffffff):return
        if clipped and end!=span:return
        values.append((span*250,end*250,hint,result,clipped,ready*250)+((word>>40,) if bins else ()))
    return lift,tuple(values)


CLICK_ROLES=('WindowServer','Dock','Spotlight','WindowManager','Finder','SystemSettings')


def wait_precheck(record,lift,offset,duration,total):
    """Overlap with each main thread's longest recorded wait, in microseconds.
    These intervals may include normal IPC sleeps and overlap each other.
    Require a matching microsecond timestamp, not just the release millisecond.
    """
    if not record or record[0]!=lift or not duration:return
    for role,(span,end,*_) in zip(CLICK_ROLES,record[1]):
        if not span or end>total+250:continue
        overlap=min(offset+duration,end)-max(offset,end-span)
        if overlap>=2000:yield f'{role}~{overlap}'


def wait_lines(record,total):
    # Wakeups are sampled on the main thread at unblock, independently
    # from scheduling latency. A pending wait has no completed sample.
    reasons={0:'unknown',1:'mutex',2:'port',3:'port-set',4:'send',5:'in-transit',
             6:'semaphore',7:'rw-read',8:'rw-write',9:'rw-upgrade',10:'ulock',
             11:'pthread-mutex',12:'pthread-read',13:'pthread-write',14:'condvar',
             15:'workqueue',16:'workloop',17:'process',18:'inheritor',19:'eventlink',
             20:'compressor',21:'parked-bound-worker',22:'busy-page',23:'plreq',24:'pager',25:'paging',
             26:'mapping',27:'memory',28:'page-in',29:'throttle',30:'exclave-core',
             31:'exclave-kit',32:'vm-entry-exclusive',33:'vm-entry-shared',34:'vm-entry-kunwire'}
    outcomes={0:'wake',1:'timeout',2:'interrupt',3:'restart'}
    if not record:return
    for role,fields in zip(CLICK_ROLES,record[1]):
        span,end,hint,result,clipped,ready,*extra=fields
        if not span and not ready and not extra:continue
        # Read after the final display check. Discard a record that
        # crossed that boundary, rather than extending the frame interval.
        if end>total+250 or ready>total+250:continue
        line=f'  MAIN {role} longest_ready_us={ready}'
        if span:
            line+=(f' blocked_us={span} wake_offset_us={end} hint={reasons.get(hint,hint)}'
                   f' result={outcomes.get(result,result)} from_before_lift={clipped}')
        if extra:
            # A bit denotes a wake after a >=2 ms sleep, not CPU residency.
            seen=extra[0]
            bits=''.join('1' if (seen>>j)&1 else '0' for j in range(16) if j*8000<total)
            line+=f' registered={seen>>16} wake_8ms_from_lift={bits}'
        yield line


def click_intervals(rows):
    """Join by device release time within this USB boot, never by arrival order."""
    clicks,paths,tasks,ca,vm,waits={},{},{},{},{},{}
    launches=set()
    def add(table,key,value):
        if key in table and table[key]!=value:table[key]=None
        else:table[key]=value
    for _,packet in rows:
        launch=(packet or {}).get('launch_mark','')
        if m:=re.fullmatch(r'MARK GUI exec ms=([0-9]{1,10}) pid=[0-9]{1,10} (Apps|Spotlight)',launch):
            if 0<int(m[1])<=0xffffffff:launches.add((int(m[1]),m[2]))
        msg=(packet or {}).get('display_mark','')
        if STAMP.fullmatch(msg):
            ms,free,goal,avail,wire,comp=(int(item.split('=')[1]) for item in msg.split()[2:])
            if max(ms,free,goal,avail,wire,comp)<=0xffffffff:
                add(vm,ms,(free,goal,avail,wire,comp))
            continue
        if (v:=click_fields(msg)):
            add(clicks,v[0],v)
            continue
        if (w:=click_wait_fields(msg)):
            add(waits,w[0]//1000,w)
            continue
        for pattern,table in ((CLICK_PATH,paths),(CLICK_TASK,tasks)):
            if not (m:=pattern.fullmatch(msg)):continue
            t,i,offset,*data=(int(s,16) for s in m.groups())
            if not t or i>8 or offset>=250000 or bool(i)!=bool(offset):continue
            add(table,(t//1000,bool(i)),(t,i,offset,*data))
        if (u:=ca_fields(msg)):
            add(ca,*u)
    samples={}
    prev=0
    for up,v in sorted(clicks.items()):
        if not v or up<prev:continue
        _,hz,a,b,c,d,miss,total,x,y,z,w=v
        first=a+b+c+d
        worst=x+y+z+w
        prev=up+total//1000
        samples.setdefault(hz,[]).append((first,worst,miss,total-first))
        memory=''
        nearby=[t for t in vm if vm[t] and abs(t-up)<=600]
        if nearby:
            t=min(nearby,key=lambda ms:(abs(ms-up),ms))
            free,goal,avail,wire,comp=vm[t]
            memory=(f' VM_offset_ms={t-up:+d} available_MiB={avail/256:.1f} '
                    f'free/target_pages={free}/{goal} compressed_pages={comp}')
        yield (f'CLICK release_ms={up} Hz={hz} first_us={first} worst_us={worst} '
               f'next_gt10ms={miss}/8 span_us={total}{memory}')
        for at,name in sorted(launches):
            if up<=at and (at-up)*1000<total:
                yield f'  EXEC {name} offset_from_lift_ms={at-up}'
        yield from wait_lines(waits.get(up),total)
        for tail,phases in ((False,(a,b,c,d)),(True,(x,y,z,w))):
            length=sum(phases)
            path=paths.get((up,tail))
            task=tasks.get((up,tail))
            if path and task and path[:3]!=task[:3]:continue
            if not path and not task:continue
            t,i,offset=(path or task)[:3]
            if (tail and offset<first) or offset+length>total:continue
            left=t+offset
            right=left+length
            detail=[f'  frame={i} at_us={left} precheck/wait/prepare/latch_us='+ '/'.join(map(str,phases))]
            if path:
                before,idle,ws,app,q,run,client,flags=path[3:]
                if (before<=phases[0]+1 and before<=idle<=length+4 and
                    ws+app<=128 and flags&~0x1ff==0 and
                    bool(flags&0x4f)==bool(ws) and (ws or not run) and (app or not client)):
                    detail.append(f'no_job_us={before}/{idle} retired_WS/app={ws}/{app}')
                    if flags&0x180:detail.append('GPU_time=unverified')
                    else:
                        us='/'.join(f'{x/19.2:.0f}' for x in (q,run,client))
                        detail.append(f'queue/WS/app_us={us}')
                    detail.append(f'bands={flags&0x4f:x} crossing={(flags>>4)&3}')
            if task:
                held,cmd,pages,policy,submit,wait,lock=task[3:]
                if held<260 and cmd<1000000 and pages<10000000:
                    detail.append(f'contact_ms={held} UFS_cmd/pages={cmd}/{pages}')
                    detail.append(f'WS_submit/fence/lock_us={submit}/{wait}/{lock}')
                age=((right+5)//1000-(policy>>48))&65535
                peak=policy&2047
                flags=(policy>>11)&127
                if policy and not policy&(1<<47) and age<=25 and 0<peak<1500 and flags&64:
                    detail.append(f'CPU_MHz={(policy>>18)&8191}/{(policy>>31)&8191} '
                                  f'peak_C={peak/10:.1f} cooling/warm/hot={flags&1}/{flags>>1&1}/{flags>>2&1} '
                                  f'trim={flags>>3&1} io_boost={flags>>4&1} gpu_vote={policy>>44&7} '
                                  f'pending={flags>>5&1} sample_age_ms={age}')
            overlap=list(wait_precheck(waits.get(up),t,offset,phases[0],total))
            if overlap:detail.append('main_wait_overlap_us='+','.join(overlap))
            yield ' '.join(detail)
            # CA reports asynchronously. A time overlap alone is not a
            # frame ID. Include update ends close to a matching validation.
            for end,times in sorted(ca.items()):
                if not times:continue
                if left<=end+124 and end<=right+5:
                    yield ca_text(end,times)
                elif not tail and task and 0<task[3]<260 and left-task[3]*1000<=end<left-124:
                    yield ca_text(end,times,'contact ')
    for hz,s in sorted(samples.items()):
        initial,slow,miss,spans=zip(*s)
        n=len(s)
        yield (f'SUMMARY Hz={hz} releases={n} first_median_us={median(initial):g} '
               f'worst_median_us={median(slow):g} first_p95_us={sorted(initial)[(95*n-1)//100]} '
               f'worst_p95_us={sorted(slow)[(95*n-1)//100]} next_gt10ms={sum(miss)}/{8*n} '
               f'next_latches/s={8*n*1e6/sum(spans):.2f}')


def pipeline_windows(rows):
    """FLOW describes actual presentations. ROOM and PIPE are cumulative
    samples of command admission and have no common clock with FLOW."""
    last_step=None
    limit=120
    for _,packet in rows:
        if not packet:continue
        # Health slot 18 retains the most recent Metal milestone even
        # when the four-part event never made it through USB. It has no PID.
        for event in packet.get('health') or ():
            if not isinstance(event,(list,tuple)) or len(event)!=3:continue
            slot,ms,value=event
            if (slot!=18 or type(ms) is not int or not 0<ms<=0xffffffff or
                    type(value) is not int or last_step==(ms,value)):continue
            last_step=(ms,value)
            if value in (0x6b00,0x6b01):
                reason='external_update' if value==0x6b00 else 'retained_surface'
                yield f'WS_FENCE ms={ms} observed={reason}'
            elif value in (0x6900,0x6906,0x6909,0x690b):
                yield f'WS_SUBMIT ms={ms} worker_queued_at_least={1<<(value&15)}'
        msg=packet.get('display_mark','')
        limit=rate_hint(limit,msg)
        if msg.startswith('MARK DPU UBWC '):
            if re.fullmatch(r'MARK DPU UBWC [0-9a-f]{1,8} [0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){3}(?:(?:/[0-9a-f]{1,8}){2})?',msg):
                ms,gpu,unexpected,other,reused,*rebind=(int(s,16) for s in msg.replace('/',' ').split()[3:])
                yield (f'UBWC ms={ms} WS_private_no_view={gpu} WS_private_with_view={unexpected} '
                       f'other_mapped={other} WS_gpu_resets={reused}' +
                       (f' WS_same_layout_resize={rebind[0]} WS_layout_change={rebind[1]}' if rebind else ''))
            continue
        if msg.startswith('MARK DPU RUN '):
            if run:=gpu_run(msg,limit):yield run
            continue
        if msg.startswith(('MARK DPU WORK ','MARK DPU WK')):
            if work:=gpu_work(msg):yield work
            continue
        if msg=='MARK DPU FENCE ready':
            yield 'PRODUCER_WAKE observed=1'
            continue
        if hit:=drag_fields(msg):
            yield drag_line(hit)
            continue
        if v:=click_fields(msg):
            up,hz,a,b,c,d,miss,us,x,y,z,w=v
            first=a+b+c+d
            worst=x+y+z+w
            yield (f'CLICK release_ms={up} Hz={hz} first_us={first} validation={a} wait={b} '
                   f'prepare={c} confirm={d} next_gt10ms={miss}/8 span_us={us} '
                   f'worst_us={worst} validation={x} wait={y} prepare={z} confirm={w}')
            continue
        if m:=TAP.fullmatch(msg):
            press,ready,wait,work,latch,flags=(int(s,16) for s in m.groups())
            total=ready+wait+work+latch
            # The kernel truncates each of the four phases to microseconds.
            if (press and 24997<=total<=1500000 and flags<=3 and
                    not (flags&1 and ready)):
                yield (f'TAP ms={press} next_us={total} validation={ready} wait={wait} '
                       f'prepare={work} latch={latch} prevalidated={flags&1} producer_retry={flags>>1}')
            continue
        if m:=re.fullmatch(r'MARK DPU DRAWABLE ([1-9]\d{0,8}) (1|64|512)',msg):
            yield f'CLIENT_PRESENT pid={m[1]} scheduled_at_least={m[2]}'
            continue
        if m:=re.fullmatch(r'MARK DPU BLANK ([01]) ([0-9a-f]{1,8}) ([0-9a-f]{1,8})',msg):
            dark,flips,ms=(int(x,16) for x in m.groups())
            if ms:yield f'BLANK ms={ms} confirmed_dark={dark} latches={flips}'
            continue
        if window:=flow_window(msg):
            a,b,n,hz,gap,wait,work,latch,ready,deep,_,_,slow=window
            yield (f'FLOW ms={a}..{b} latches/s={n*1000/(b-a):.2f} '
                   f'prior_ready={ready}/{n} queued={deep}/{n} ge50={slow} '
                   f'mean_us before_validation={gap} wait={wait} prepare={work} latch={latch}'
                   +frame_tail(msg))
            continue
        msg=packet.get('perf_mark','')
        if msg=='MARK MEMLAT UI hold=120':
            yield 'MEMLAT initial_request hold_ms=120'
            continue
        if m:=re.fullmatch(r'MARK MEMLAT rc=(-?\d{1,5}) p=(\d{1,3}) st=(-?\d{1,10}) seq=(\d{1,10}) '
                            r'mode=(-?\d) valid=([0-9a-f]{1,3}) bad=([0-9a-f]{1,3}) rb=(-?\d{1,5})',msg):
            rc,param,status,seq,mode=map(int,m.groups()[:5])
            valid,bad=int(m[6],16),int(m[7],16)
            if valid|bad>0x7ff or valid&bad or seq>0xffffffff:continue
            if rc:
                yield f'MEMLAT fault rc={rc} param={param} status={status} seq={seq} mode={mode} rollback={m[8]}'
            elif seq and not status and not bad and m[8]=='0':
                # Subsequent transitions are deliberately not logged.
                # These acknowledge requests, not instantaneous DDR rates.
                if valid==0x7ff and mode==0 and param==35:
                    yield f'MEMLAT initial_readback=11/11 seq={seq}'
                elif not valid and mode in (0,1) and param==33:
                    yield f'MEMLAT first_ack={("adaptive","high")[mode]} seq={seq}'
            continue
        if msg=='MARK GMU motion denied':
            yield 'MOTION rejected, 902 MHz requests disabled'
            continue
        if m:=re.fullmatch(r'MARK GMU motion ms=(\d{1,10}) n=(\d{1,10}) high=(\d{1,10}) ack902=(\d{1,10}) die=(\d{1,3})(?: t([0-9a-f]{1,8})/([0-9a-f]{1,8})(?: c([0-9a-f]{1,8}))?)?',msg):
            # Eligible CPU worker samples and GPU jobs have distinct
            # denominators. An ACK can outlast the last request window.
            end,n,high,ack,die=map(int,m.groups()[:5])
            tail,takes,cost=(int(v or '0',16) for v in m.groups()[5:])
            if cost>n:continue
            extra=f' tail_high={tail} WS_vote_attempts={takes}' if m[6] else ''
            if m[8]:extra+=f' WS_cost_samples={cost}'
            if (0<end<=0xffffffff and 0<=tail<=high<=n<=0xffffffff and ack<=0xffffffff
                    and (0<die<650 if n else die==0 and (ack or takes))):
                yield (f'MOTION end_ms={end} high_samples={high}/{n} retired_902_BW9={ack} '
                       f'eligible_TSENS5_max_C={die/10:.1f}' if n else
                       f'MOTION end_ms={end} high_samples=0/0 retired_902_BW9={ack} eligible_TSENS5_max_C=unknown')+extra
            continue
        if msg=='MARK GMU 826 denied':
            yield 'GPU 826 MHz vote declined, disabled for this boot'
            continue
        if m:=re.fullmatch(r'MARK GMU STEP ms=(\d{1,10}) active=(\d{1,10}) ack826=(\d{1,10})(?: open=(\d{1,10}))?',msg):
            end,active,ack,opening=map(int,m.groups('0'))
            if 0<end<=0xffffffff and opening<=active and max(active,ack)<=0xffffffff and (active or ack):
                extra=f' open_samples={opening}' if m[4] is not None else ''
                yield f'STEP end_ms={end} active_samples={active} retired_826_BW9={ack}'+extra
            continue
        if msg=='MARK GMU DDR denied':
            yield 'DDR rejected, extra requests disabled'
            continue
        if m:=re.fullmatch(r'MARK GMU DDR ms=(\d{1,10}) 422=(\d{1,10}) 646=(\d{1,10})(?: ui=(\d{1,10}))?',msg):
            # Jobs completed with the corresponding firmware ACK. These
            # samples are independent of FLOW and are not clock readings.
            end,bw5,bw7,takes=map(int,m.groups('0'))
            if 0<end<=0xffffffff and 0<bw5+bw7+takes<=0xffffffff:
                extra=f' handoff_646={takes}' if m[4] is not None else ''
                yield f'DDR end_ms={end} retired_422_BW5={bw5} retired_646_BW7={bw7}{extra}'
            continue
        if m:=re.fullmatch(r'MARK WS METAL pid=([1-9]\d{0,8}) step=6b0([01])',msg):
            reason='external_update' if m[2]=='0' else 'retained_surface'
            yield f'WS_FENCE pid={m[1]} observed={reason}'
            continue
        if m:=re.fullmatch(r'MARK WS METAL pid=([1-9]\d{0,8}) step=69(00|06|09|0b)',msg):
            # Sparse offload milestones, not a rate or a presentation.
            yield f'WS_SUBMIT pid={m[1]} worker_queued_at_least={1<<int(m[2],16)}'
            continue
        if m:=re.fullmatch(r'MARK GMU PIPE f=(\d{1,10}) ws=(\d{1,10})/(\d{1,10}) client=(\d{1,10})/(\d{1,10})',msg):
            f,w2,w3,c2,c3=map(int,m.groups())
            if 0<sum((w2,w3,c2,c3))<=f<=0xffffffff:
                yield f'ISSUED fence={f} ws_depth2={w2} ws_depth3={w3} client_depth2={c2} client_depth3={c3}'
        if m:=re.fullmatch(r'MARK GMU ROOM ws=([01]) calls=(\d{1,10}) busy=(\d{1,10}) try=(\d{1,10}) back=(\d{1,10})(?: b([0-9a-f]{1,8})/([0-9a-f]{1,8}))?',msg):
            ws,calls,busy,tried,back=map(int,m.groups()[:5])
            extra=''
            if m[6]:
                bg,blocked=int(m[6],16),int(m[7],16)
                if ws or not blocked<=bg<=calls or blocked>busy or busy-blocked>calls-bg:continue
                extra=f' background={bg} background_pending={blocked}'
            if 0<calls<=0xffffffff and busy<=calls and back<=tried<=0xffffffff:
                yield f'ADMISSION ws={ws} calls={calls} pending={busy} tried={tried} fallback={back}'+extra
        if re.fullmatch(r'MARK GMU CHAIN [0-9a-f]{1,8} [0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){6,7}',msg):
            calls,initial,context,vm,scope,dependency,fence,growth,*pages=(int(v,16) for v in msg.replace('/',' ').split()[3:])
            denied=initial+context+vm+scope+dependency+fence
            if calls and not calls%512 and growth+denied+sum(pages)<=calls:
                yield (f'CHAIN WS_calls={calls} fallback={denied} eligibility={initial} context={context} '
                       f'mapping={vm} cache_scope={scope} conflict={dependency} explicit_fence={fence} '
                       f'issued_after_private_growth={growth}'+(f' issued_disjoint_pages={pages[0]}' if pages else ''))
        if re.fullmatch(r'MARK GMU MAP [0-9a-f]{1,8} [0-9a-f]{1,16}(?:/[0-9a-f]{1,16}){3}(?: i[0-9a-f]{1,16})?',msg):
            raw,_,live=msg.partition(' i')
            marker,hits,walks,saved,frames=(int(v,16) for v in raw.replace('/',' ').split()[3:])
            if live and int(live,16)>hits:continue
            # Counters are global. The reporting interval uses the client job count.
            if marker and not marker%2048 and hits<=saved<=hits*6480:
                yield (f'MAP client_marker={marker} reused={hits} walked={walks} '
                       f'avoided_pages={saved} scanout_reused={frames}' + (f' live_mapping_hits={int(live,16)}' if live else ''))
        if re.fullmatch(r'MARK GMU PATH(?: [0-9a-f]{1,8}){8}',msg):
            total,bad,empty,mixed,local,own,allowed,issued=(int(v,16) for v in msg.split()[3:])
            if (0<total and total%512==0 and bad+empty<=total and local<=mixed<=total
                    and own<=empty and issued<=allowed<=total-bad and local+own<=allowed):
                yield (f'CLIENT jobs={total} invalid={bad} empty={empty} global_mixed={mixed} '
                       f'local_clear={local} private_only={own} eligible={allowed} deferred={issued}')


def frame_header(msg,limit=120):
    """All six records carry the same latch count, even if FLOW was evicted."""
    if not msg.startswith('MARK DPU '):return
    if msg.startswith('MARK DPU RUN '):
        if v:=gpu_fields(msg,limit):return 'RUN',v[:3]
        return
    if msg.startswith('MARK DPU FLOW '):
        if v:=flow_window(msg):return 'FLOW',v[:3]
        return
    for kind,pattern,size in (('LOAD',LOAD,10),('ASYNC',ASYNC,12),('PRESSURE',PRESSURE,6),('YIELD',YIELD,7)):
        hit=pattern.fullmatch(msg)
        if not hit:continue
        v=tuple(int(x,16) for x in hit.groups()[:size])
        a,b,n=v[:3]
        if not a or not 4000<=b-a<=4501 or not 8<=n or n*1000>limit*(b-a)+2000:return
        if kind=='LOAD':
            if not valid_load(v[:3],tuple(int(x,16) for x in hit.groups() if x is not None)):return
        elif kind=='ASYNC':
            if not valid_counts(v):return
        elif kind=='PRESSURE':
            matched,renewed,requests=v[3:]
            if not renewed<=matched<=n or not (requests or matched) or requests>b-a+1:return
        else:
            checks,sleeps,timeouts,us=v[3:]
            if not checks or not timeouts<=sleeps<=checks or (not sleeps and us) or us>1000000:return
        return kind,v[:3]


def pacing_line(a,b,n,records):
    """Compare retired GPU work with confirmed frames across the same window.

    One displayed frame can involve multiple WindowServer jobs. Do not add
    the GPU time to any presentation phase or treat it as touch latency.
    """
    flows=records.get('FLOW',())
    if len(flows)!=1:return
    flow=next(iter(flows))
    m=FLOW.fullmatch(flow)
    if not m or m[20] is None:return
    hz,gap,wait,prepare,latch=(int(m[i],16) for i in range(4,9))
    slow,late,peak,direct,fast,streak=(int(m[i],16) for i in (13,14,16,17,19,20))
    runs=records.get('RUN',())
    gpu='WS_us/latch=unknown'
    if len(runs)==1:
        fields=gpu_fields(next(iter(runs)),hz)
        if fields and fields[:3]==(a,b,n):
            _,_,_,seen,valid,_,run,_,_,clock=fields
            # Use raw ticks to avoid multiplying an already rounded mean.
            # Missing retirements could systematically hide the longest jobs.
            if valid==seen and 18240<=clock<=20160:
                gpu=(f'WS_us/latch~{run*valid*5/(96*n):.0f} '
                     f'WS_us/job~{run*5/96:.0f} jobs={valid}')
    return (f'PACING ms={a}..{b} Hz={hz} latches/s={1000*n/(b-a):.2f} '
            f'le10ms={fast}/{n} best_run={streak} ge20ms={late} ge50ms={slow} '
            f'worst_ms={peak/1000:.3f} direct={direct}/{n} '
            f'validation_us={gap} wait_us={wait} prepare_us={prepare} confirm_us={latch} {gpu}')


def frame_intervals(rows,*,pacing=False):
    """Count each surviving device interval once. Do not fill gaps or join timings."""
    groups={}
    limit=120
    for _,p in rows:
        if not p:continue
        msg=p.get('display_mark','')
        limit=rate_hint(limit,msg)
        header=frame_header(msg,limit)
        if not header:continue
        kind,(a,b,n)=header
        kinds=groups.setdefault((a,b),{}).setdefault(n,{})
        kinds.setdefault(kind,set()).add(msg)
    total=duration=valid=at_goal=skipped=last_end=0
    keys=sorted(groups)
    for index,(a,b) in enumerate(keys):
        counts=groups[a,b]
        # Reject both sides of an overlap or a disagreement on frame count.
        overlap=a<last_end or (index+1<len(keys) and keys[index+1][0]<b)
        last_end=max(b,last_end)
        if len(counts)!=1 or overlap:
            skipped+=1
            continue
        n,records=next(iter(counts.items()))
        if pacing:
            line=pacing_line(a,b,n,records)
            if not line:
                skipped+=1
                continue
            yield line
        valid+=1
        dt=b-a
        at_goal+=n*1000>=100*dt
        total+=n
        duration+=dt
        if not pacing:
            yield (f'FRAMES ms={a}..{b} n={n} latches/s={n*1000/dt:.2f} '
                   f'records={",".join(sorted(records))}')
    if valid or skipped:
        rate=f'{total*1000/duration:.2f}' if duration else 'unknown'
        label='excluded' if pacing else 'conflicted'
        yield (f'COVERAGE windows={valid} observed_ms={duration} latches={total} '
               f'latches/s={rate} windows_ge100={at_goal} {label}={skipped}')


def ca_breakdown(rows):
    """Group received slow CA updates. Duplicate times do not acquire extra weight."""
    seen={}
    for _,packet in rows:
        sample=ca_fields((packet or {}).get('display_mark',''))
        if not sample:continue
        end,v=sample
        if len(v)<27:continue
        if seen.setdefault(end,v)!=v:seen[end]=None
    data=[v for v in seen.values() if v is not None]
    yield f'CA received={len(data)} ambiguous={len(seen)-len(data)} selected updates only, 250 us ticks. No FPS inference.'
    def group(name,values):
        unsaturated=[v for v in values if 511 not in v[1:5]]
        if not values:return
        yield f'{name} samples={len(values)} unclipped={len(unsaturated)}'
        if not unsaturated:return
        def means(samples,pairs):
            return ' '.join(f'{key}={sum(v[index] for v in samples)*.25/len(samples):.2f}'
                            for key,index in pairs)
        yield '  mean_ms '+means(unsaturated,[('encode',1),('drain',2),('finish',3),('main_cpu_encode',4),
                  ('resource',5),('import',6),('pipeline',7),('commands',8),('submit',9),('wait',10),('reset',11)])
        yield '  inside_encode_ms '+means(unsaturated,[('alloc',19),('BO',22),('GPUmap',23),
                  ('CPUmap',26),('alloc_lock',25)])
        views=[v for v in unsaturated if len(v)==42 and (v[41]>>3)]
        if views:
            yield f'  CPU_views n={len(views)} '+means(views,[('CPUmap_ms',26),('IO_map_ms',40)])+' '+ ' '.join(
                f'{name}_updates={sum(bool(v[41]&(1<<bit)) for v in views)}'
                for bit,name in enumerate(('linear','tiled','UBWC')))
        extended=[v for v in unsaturated if len(v)>=40 and v[2]>=6]
        if extended:
            # Worker phases include only completed samples. Parallel work and
            # the main-thread condition wait can cover the same wall time.
            labels=('main_cpu','condition','plan','PM4','submit_lock','cache_IB','ioctl','post')
            yield f'  drain_overlap_ms n={len(extended)} '+means(extended,zip(labels,range(32,40)))
    yield from group('encode_ge10ms',[v for v in data if v[1]>=40])
    yield from group('encode_lt10ms_drain_ge4ms',[v for v in data if v[1]<40 and v[2]>=16])
    gaps=[v for v in data if 240<=v[0]<440 and v[1]>=8 and v[24]!=511]
    if gaps:
        cpu=sum(v[24] for v in gaps)*.25/len(gaps)
        gap=sum(v[0] for v in gaps)*.25/len(gaps)
        yield f'gap_60_to_110ms_encode_ge2ms n={len(gaps)} mean_gap_ms={gap:.2f} main_cpu_ms={cpu:.2f} off_cpu_est_ms={gap-cpu:.2f}'
        timed=[v for v in gaps if len(v)>=40]
        if timed:
            yield (f'  primary_wake n={len(timed)} no_ask={sum(not v[31] for v in timed)} '
                   f'first_due_ge10ms_before_begin={sum(bool(v[31]) and v[28]+40<=v[0] for v in timed)}')


def report(directory,*,matched=False,recent=False,idle=False,edge=False,pipeline=False,frames=False,pacing=False,drag=False,clicks=False,breakdown=False):
    for entry, rows in watch['read'](directory).items():
        if breakdown:
            yield f'USB {entry} sampled compositor costs. CPU and wall times overlap.'
            yield from ca_breakdown(rows)
            continue
        if drag or clicks:
            for _,packet in rows:
                m=re.fullmatch(r'MARK DPU CAHZ ([0-9a-f]{1,2})',(packet or {}).get('display_mark',''))
                if m and (hz:=int(m[1],16)) in PANEL_RATES:
                    yield f'USB {entry} primary rate read Hz={hz} (notification clock)'
        if clicks:
            yield f'USB {entry} release and 8 subsequent intervals. Durations overlap. Frame 0 is the first new validation.'
            yield 'no_job_us before validation / whole interval. GPU totals use completed jobs. crossing bits: 1 prior, 2 pending.'
            yield 'GPU bands 1 <=422, 2 646, 4 902, 8 unknown, 40 826 (hex mask). CA is time-correlated only. CPU peaks are sensor readings.'
            yield from click_intervals(rows)
            continue
        if drag:
            yield f'USB {entry} both latches near delivered motion in one contact. Missed records are excluded.'
            yield from drag_intervals(rows)
            continue
        if pacing:
            yield f'USB {entry} complete FLOW tails. Check for pauses and align with the actual gesture.'
            yield 'WS_us/latch is retired desktop GPU work divided by confirmed frames. It overlaps display phases.'
            yield from frame_intervals(rows,pacing=True)
            continue
        if frames:
            yield f'USB {entry} confirmed windows only. Mixed activity may include pauses. Timing details require --paired.'
            yield from frame_intervals(rows)
            continue
        if pipeline:
            yield f'USB {entry} confirmed display intervals and cumulative GPU queue samples'
            yield from pipeline_windows(rows)
            continue
        if edge:
            yield f'USB {entry} E/P at submission only. Flags indicate occurrences, not residency.'
            yield 'Only whole FLOW windows are nested. GMU transition logging is capped.'
            yield from edge_windows(rows)
            continue
        if idle:
            yield f'USB {entry} 15–180 s with at most 1 latch/s. Input and CPU activity can still occur.'
            yield 'Only complete DVFS windows. CPU sensor peaks are neither averages nor skin temperatures.'
            yield from quiet_windows(rows)
            yield 'STILL uses adjacent USB cycles without latches, sync edges, touch or client GPU submits.'
            yield 'Disk and CPU slots are offset from FE. Cached TSENS values can repeat. Check BLANK separately.'
            yield from power_windows(rows)
            continue
        if recent:
            yield f'USB {entry} last six valid intervals, including those with no nearby contact.'
            yield 'FB contact samples follow FE by 22 packets. Zero flips can mean a static screen.'
            yield from list(activity(rows,include_quiet=True))[-6:]
            continue
        if matched:
            yield f'USB {entry} consecutive FLOW, LOAD and ASYNC only. Window means in us per latch.'
            yield 'WS measurements overlap each other and the four display phases. Never add the two sets.'
            yield from paired(rows)
            continue
        yield f'USB {entry} INTF1 frame count and DPU latches. Neither measures panel TE.'
        yield 'INTF1 estimates use critical VM4K brackets. FE estimates use adjacent FF clocks.'
        yield 'FB is offset by 22 packets. Contact windows can include pauses and unrelated animations.'
        yield 'CAD counts well-sampled TE intervals during flips only. No samples does not imply 60 Hz.'
        yield 'COPY yield_to_confirmation includes timer callbacks. It is not a measured latency saving.'
        yield 'COST map includes a direct scanout attempt and any prior slot wait before IOKit map().'
        yield from transfers(rows)
        yield from runtime(rows)
        yield from phases(rows)
        yield from hfi_windows(rows)
        yield from budgets(rows)
        yield from legacy(rows)
        yield from activity(rows)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    mode=parser.add_mutually_exclusive_group()
    mode.add_argument('--paired',action='store_true',help='compare confirmed frames and matching WindowServer work')
    mode.add_argument('--recent',action='store_true',help='show recent intervals including animations without touch')
    mode.add_argument('--idle',action='store_true',help='compare low-change display intervals and CPU sensor peaks')
    mode.add_argument('--edge',action='store_true',help='show EDGE cluster samples with contained frame intervals')
    mode.add_argument('--pipeline',action='store_true',help='show display readiness and GPU command queue depths')
    mode.add_argument('--clicks',action='store_true',help='match first and worst post-release intervals with device timestamps')
    mode.add_argument('--breakdown',action='store_true',help='group sampled slow compositor updates by encode and submission time')
    mode.add_argument('--drag',action='store_true',help='aggregate confirmed single-contact movement intervals by panel mode')
    mode.add_argument('--frames',action='store_true',help='count surviving confirmed windows once even when FLOW is lost')
    mode.add_argument('--pacing',action='store_true',help='compare long frames and desktop GPU work per confirmed frame')
    args = parser.parse_args()
    print(*report(args.capture,matched=args.paired,recent=args.recent,idle=args.idle,edge=args.edge,pipeline=args.pipeline,
                  frames=args.frames,pacing=args.pacing,drag=args.drag,clicks=args.clicks,breakdown=args.breakdown), sep='\n')
