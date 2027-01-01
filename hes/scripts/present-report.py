"""Compare F9/FC/FB and optional FE/DF counters per USB entry."""
import argparse
import json
from pathlib import Path
from hes_touch_stage import TOUCH_PATH, stage_name
from hes_dpu_counts import DPU_COUNTS

GROUPS = {
    'F9': ('ws_enter', 'ws_locked', 'ws_leave', 'ws_wait', 'ws_wait_done'),
    'FC': ('present_attempts', 'deferred', 'lock_busy', 'writer_pending', 'copy_changed'),
    'FB': ('contact_frames', 'hid_down', 'hid_up', 'hid_errors'),
}

def consecutive(previous, current, keys):
    a, q, left = previous
    b, p, right = current
    if left!=right or not 0 <= b-a <= 20_000_000_000:
        return False
    # Each counter group has one fixed slot per 128 EP0 transfers.
    if 'seq' in p or 'seq' in q:
        if not all(type(x.get('seq')) is int for x in (p,q)) or p['seq']!=q['seq']+128:
            return False
    if 'tick' in p or 'tick' in q:
        if not all(type(x.get('tick')) is int for x in (p,q)) or p['tick']<=q['tick']:
            return False
    return all(p[k]>=q[k] for k in keys)

def report(rows):
    # Host receive time only. Never carry counters across devices or capture gaps.
    samples = {}
    groups = dict(GROUPS, FE=DPU_COUNTS, DF=TOUCH_PATH)
    segment = 0
    entry = None
    previous = None
    for row in rows:
        if not isinstance(row,dict):
            segment += 1
            continue
        if 'devices' in row:
            segment += 1
            previous = None
            continue
        if 'ep0' not in row:
            continue
        if type(row.get('unix_ns')) is not int or type(row.get('entry')) is not int or not isinstance(row['ep0'],list):
            segment += 1
            continue
        bad = row.get('invalid') or row.get('rc') or row.get('continuous') is False
        if bad or row['entry']!=entry:
            segment += 1
            previous = None
        entry = row['entry']
        for packet in row['ep0']:
            if not isinstance(packet,dict):
                segment += 1
                continue
            # Two intact FB slots can surround a missing batch of other types.
            # Follow the whole stream, including packets that carry no counters.
            if 'seq' in packet or 'tick' in packet:
                seq,tick=packet.get('seq'),packet.get('tick')
                if not all(type(v) is int and 0<=v<=0xffffffff for v in (seq,tick)):
                    segment += 1
                    previous = None
                    continue
                if previous and (seq!=previous[0]+1 or tick<previous[1]):
                    segment += 1
                previous = (seq,tick)
            elif previous:
                segment += 1
                previous = None
            for label, keys in groups.items():
                if all(type(packet.get(k)) is int and 0<=packet[k]<=0xffffffff for k in keys):
                    samples.setdefault((entry,label), []).append((row['unix_ns'],packet,segment))
        if bad:
            segment += 1
    if not samples:
        yield 'No counter samples'
    for entry in sorted({key[0] for key in samples}):
        yield f'USB {entry}'
        for label, keys in groups.items():
            series = samples.get((entry,label), [])
            if label in ('FE','DF') and not series:
                continue
            if not series:
                yield f'{label} unavailable'
                continue
            start = 0
            for end in range(1, len(series)+1):
                if end < len(series) and consecutive(series[end-1],series[end],keys):
                    continue
                a, first, _ = series[start]
                b, last, _ = series[end-1]
                line = f'{label} n={end-start} span={(b-a)/1e9:.1f}s '
                line += ' '.join(f'{k}={first[k]}->{last[k]}' for k in keys)
                if label=='FB':
                    stages=[]
                    for _,p,_ in series[start:end]:
                        stage=stage_name(p.get('goodix_stage')) or 'unknown'
                        if not stages or stages[-1]!=stage:
                            stages.append(stage)
                    line += ' goodix='+'->'.join(stages)
                if label=='FC':
                    head = [p.get('head_retries') for _,p,_ in series[start:end]]
                    if all(isinstance(v,int) for v in head):
                        line += f' head_retries={head[0]}->{head[-1]} peak={max(head)}'
                    if isinstance(last.get('last_reason'),int):
                        line += f" last_reason={last['last_reason']:#x}"
                yield line
                start = end

def records(path):
    with path.open() as stream:
        for line in stream:
            try:
                row = json.loads(line)
            except json.JSONDecodeError:
                row = None
            yield row

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('captures',type=Path,nargs='+')
    for path in parser.parse_args().captures:
        print(path)
        print(*report(records(path/'raw.jsonl' if path.is_dir() else path)),sep='\n')
