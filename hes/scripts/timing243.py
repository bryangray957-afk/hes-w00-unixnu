"""Observe one D243 Fastboot reboot, with no partition writes. Requires timing-enabled boot_a."""
import argparse, json, statistics, subprocess, time
from pathlib import Path
import watch190

def gap(rows):
    if len(rows)!=3 or len({r['location'] for r in rows})!=1:
        raise ValueError('unexpected USB transitions')
    a,b,c=[r['devices'] for r in rows]
    if b!=[] or not all(isinstance(d,list) and len(d)==1 and d[0][:2]==[6353,53261] for d in (a,c)) or a==c:
        raise ValueError('expected Fastboot, disconnect, fresh Fastboot')
    return rows[2]['seconds']-rows[1]['seconds']

def classify(duration, baseline, profile='reset'):
    delta=duration-baseline
    labels={'reset':('no_reset_call','reset_error','reset_success'),
            'hs':('preflight_denied','transition_failed','utmi_ready_other_trace','utmi_reset_timeout','utmi_reset_success','event_cleanup_failed','other_preflight_flags'),
            'mux':('pipe_selected_phys_awake_bits','pipe_selected_suspend_or_reset','mux_bits_set_or_changed'),
            'pipe':('only_pipe_stopped','all_running','changed_or_other_clocks_stopped'),
            'dctl':('all_ones','cleared_after_timeout','still_set')}
    for i,label in enumerate(labels[profile],1):
        if abs(delta-5*i)<=1.0:
            return label
    return 'inconclusive'

def hs3_absolute(duration, baseline):
    # Includes 6 s at entry and a further 6 s only for the publication path.
    labels=('preflight_denied','transition_failed','utmi_ready_other_trace',
            'utmi_reset_timeout','utmi_reset_success','event_cleanup_failed','other_preflight_flags')
    for i,name in enumerate(labels,1):
        offset=6+11*i+(6 if i in (3,4,5) else 0)
        if abs(duration-baseline-offset)<=1:return name
    return 'inconclusive'

def differential(duration, reference):
    # D243 hs2 -> hs3. Only interpret differences if the execution path repeated.
    labels={0:'no_marker',6:'before_handoff_only',
            12:'preflight_denied_or_publication_interrupted',
            18:'transition_failed',30:'utmi_ready_other_trace',
            36:'utmi_reset_timeout',42:'reset_success_or_cleanup_failed',
            48:'other_preflight_flags'}
    for offset,name in labels.items():
        if abs(duration-reference-offset)<=1.0:return name
    return 'inconclusive'

def flatten(rows):
    for r in rows:
        if 'bInterfaceClass' not in r and 'idVendor' in r and 'locationID' in r:
            yield r
        yield from flatten(r.get('IORegistryEntryChildren',[]))

def target_fastboot(rows,port,serial,devices):
    if len(devices)!=1 or devices[0][:2]!=[6353,53261]:
        return False
    return [r.get('locationID') for r in rows if r.get('USB Serial Number')==serial]==[port]

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--profile',choices=('reset','dctl','pipe','mux','hs','hs3'),required=True)
    p.add_argument('--serial',required=True)
    p.add_argument('--out',type=Path,required=True)
    p.add_argument('--baseline',type=Path,nargs='+',required=True)
    p.add_argument('--reference',type=Path)
    args=p.parse_args()
    if (args.profile=='hs3') != bool(args.reference):p.error('hs3 requires an hs2 reference only')
    samples=[gap([json.loads(line) for line in f.read_text().splitlines()]) for f in args.baseline]
    if len(samples)<3 or max(samples)-min(samples)>0.8:
        raise SystemExit('unstable baseline')
    baseline=statistics.median(samples)
    if args.reference:
        reference=[json.loads(line) for line in args.reference.read_text().splitlines()]
        baseline=gap(reference)
    def fb(*cmd):
        return subprocess.check_output(['fastboot','-s',args.serial,*cmd],stderr=subprocess.STDOUT,timeout=8,text=True)
    if 'current-slot: a' not in fb('getvar','current-slot'):
        raise SystemExit('unexpected slot')
    initial=list(flatten(watch190.snapshot()))
    port=watch190.locate(initial,args.serial)
    if args.reference and reference[0]['location']!=port:raise SystemExit('different reference port')
    events=[]
    start=last=time.monotonic()
    with args.out.open('x') as log:
        while time.monotonic()-start<170:
            raw=watch190.poll()
            now=time.monotonic()
            if raw is None or now-last>1:
                raise SystemExit('sampling gap, inconclusive')
            last=now
            rows=list(flatten(raw))
            devices=[list(x) for x in watch190.identify(rows,port)]
            if not events or devices!=events[-1]['devices']:
                item=dict(seconds=round(now-start,3),location=port,devices=devices,details=watch190.details(rows,port))
                events.append(item)
                print(json.dumps(item),file=log,flush=True)
                known=target_fastboot(rows,port,args.serial,devices)
                if len(events)==1:
                    if not known:raise SystemExit('expected target Fastboot')
                    print(fb('reboot'),flush=True)
                elif devices and not known:
                    # Continue passive capture through enumeration and disconnect.
                    print(json.dumps(item),flush=True)
                elif known and len(events)>=3:
                    if len(events)!=3:
                        print('Additional USB transitions, see capture. Timing inconclusive.')
                        return
                    duration=gap(events)
                    if 'current-slot: a' not in fb('getvar','current-slot'):
                        raise SystemExit('slot changed')
                    print(json.dumps(dict(seconds=round(duration,3),baseline=baseline,profile=args.profile,estimate=differential(duration,baseline) if args.reference else classify(duration,baseline,args.profile))))
                    return
            time.sleep(.2)
    raise SystemExit('timeout, no retry')

if __name__=='__main__':
    main()
