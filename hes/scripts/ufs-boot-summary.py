"""Compare cumulative UFS counters across boots without joining USB event fragments."""
import argparse
import json
from pathlib import Path
from hes_cq_wait import CQ_WAIT
from hes_s1_diag import S1_DIAG, S1_REVOKES

def summarize(path, gui_flags=False):
    with Path(path).open() as lines:
        yield from summarize_lines(lines, gui_flags=gui_flags)


def only_entry(paths, entry, seconds=None, gui_flags=False):
    """Use the selected USB appearance as zero, even after a silent boot."""
    def rows():
        for path in paths:
            with Path(path).open() as lines:
                yield from lines
    yield from summarize_lines(rows(), selected=entry, seconds=seconds, gui_flags=gui_flags)


def gui_milestones(packet):
    """EB and versioned FB carry hes_gui_events even if DA is displaced."""
    seq=packet.get('seq')
    if type(seq) is not int or not 0<=seq<=0xffffffff:
        return packet
    if seq%128==96:
        flags=packet.get('gui_bits')
    elif seq%128==36 and 'goodix_stage' in packet:
        flags=packet.get('touch_events')
    else:
        return packet
    if type(flags) is not int or not 0<=flags<=0xffff:
        return packet
    names=('WindowServer','loginwindow','Finder','Dock','Setup Assistant')
    # DA alone adds the GPU client flag at bit 14.
    return dict(packet,exec_seen=[name for i,name in enumerate(names) if flags&(1<<i)],
                surface_transferred=bool(flags&0x1000),swap_retired=bool(flags&0x2000))


def summarize_lines(lines, selected=None, seconds=None, gui_flags=False):
    start=None
    previous=None
    seen=set()
    entry=None
    metrics={}
    groups=(
        CQ_WAIT,
        ('alias_pages','view_pages','alias_io','view_io','alias_unmanaged','alias_cache','alias_unwritable'),
        ('irq_slow','irq_peak_ticks','irq_site','md_setup_ms','s1_wait_ms','s1_install_ms','s1_revoke_ms'),
        S1_DIAG,
        S1_REVOKES,
        ('buffers','generic_md','bad_length','bad_direction','prepare_fail','map_fail','generic_pages'),
        ('s1_phase','s1_error','s1_control','iova_pages','iova_releases','s1_commands','s1_fsr'),
        ('wfe_windows', 'cq_short', 'cq_deadline', 'cq_backoff', 'cq_irq_sleep', 'cq_missed', 'wfe_us'),
        ('rsc_version', 'rsc_error', 'bcm_read', 'bcm_raised', 'bcm_confirmed', 'mc_before', 'mc_after'),
        ('prime_attr','selected_khz','cap_khz','last_set_code','get_code','get_khz','prime_reads'),
        ('perf_version','perf_error','perf_mode','cpu0_khz','cpu1_khz','perf_sets','peak_deci_c'),
        ('lock_ms','copy_ms','surface_ms','retired_ms'),
        ('queue_peak','pool_full','wide_batches'),
        ('mac_depth','device_depth','lu_depth','hw_queues','its_stage','its_detail','esi_ready','esi0','esi1',
         'its_cpu','its_write','its_before','its_after','its_seen','its_polls'),
        ('ahead_read','ahead_used','ahead_discard','ahead_errors'),
        ('direct_pages','client_attempts','unsupported','alignment','mapping','full','quarantine'),
        ('scatter_pages','max_queues','completed_mask','poll_commands','io_normal','io_low','io_background'),
    )
    first_io=last_io=e3=e7=e8=None
    # Host receipt boundaries only. Never subtract these from device timestamps.
    ws_start=ws_sample=None
    ws_service=ws_covered=ws_light=0.0
    ws_commands=0
    temp_max=temp_at=ws_first=ws_last=ws_value=None
    temp_count=0
    ws_gap=False
    def snapshot(label,stamp):
        msg=[label,f'{(stamp-start)/1e9:.1f}s']
        if temp_count:
            msg.extend((f'tsens_samples={temp_count}',f'tsens_max_deci_c={temp_max}',
                        f'tsens_max_s={(temp_at-start)/1e9:.2f}'))
        if ws_value is not None:
            msg.extend((f'ws_ok={ws_value[0]}',f'ws_error={ws_value[1]}',
                        f'ws_unchanged_s={(ws_last-ws_first)/1e9:.2f}',f'ws_last_s={(ws_last-start)/1e9:.2f}'))
        if 'surface_transferred' in label and ws_start is not None and stamp>ws_start:
            msg.append(f'ws_to_surface_s={(stamp-ws_start)/1e9:.2f}')
            if ws_covered:
                msg.extend((f'ws_sampled_s={ws_covered:.2f}',f'ws_commands={ws_commands}',
                            f'ws_service_s={ws_service:.3f}',f'ws_light_s={ws_light:.2f}'))
        if first_io and last_io and last_io[0]>first_io[0]:
            seconds=(last_io[0]-first_io[0])/1e9
            for key,label_io in [('disk_pages','physical'),('demand_pages','demand')]:
                pages=last_io[1][key]-first_io[1][key]
                if pages>=0:msg.append(f'{label_io}_MiB/s={pages/256/seconds:.2f}')
        if e3 and e3['counter_hz'] and e3['ufs_commands']:
            busy=e3['ufs_ticks']/e3['counter_hz']
            msg.extend((f"batches={e3['ufs_commands']}",f"mean_ms={busy*1000/e3['ufs_commands']:.3f}",f"service_s={busy:.2f}"))
        if e3 and all(k in e3 for k in ('tx_gear','tx_lanes','rx_gear','rx_lanes')):
            msg.append('tx=G%dX%d rx=G%dX%d'%(e3['tx_gear'],e3['tx_lanes'],e3['rx_gear'],e3['rx_lanes']))
        if e7 and e7['service_ticks'] and e7['total_reads']:
            msg.extend((f"route={100*e7['route_ticks']/e7['service_ticks']:.2f}%",
                        f"KiB/batch={4*e7['total_pages']/e7['total_reads']:.2f}"))
            if e3 and e3['counter_hz'] and e7['route_ticks']<=e7['service_ticks']:
                msg.append(f"service_MiB/s={e7['total_pages']*e3['counter_hz']/256/e7['service_ticks']:.2f}")
                scale=1000/(e3['counter_hz']*e7['total_reads'])
                msg.extend((f"scan_ms/batch={scale*e7['route_ticks']:.3f}",
                            f"other_ms/batch={scale*(e7['service_ticks']-e7['route_ticks']):.3f}"))
        if e8:
            msg.append("sweep="+str(int((e8["mcq_flags"]&192)==64)))
            msg.append("pinned_routes="+str(int((e8["mcq_flags"]&192)==192)))
            msg.append("active_routes="+str(int((e8["mcq_flags"]&192)==128)))
            msg.extend(f'{k}={e8[k]}' for k in ('commands','pairs','irqs','missed','idle_cycles','mcq_error','storage_fault'))
        # Independent packets need not refer to the same instant.
        for group in groups:
            packet=metrics.get(group[0],{})
            msg.extend(f'{k}={packet[k]}' for k in group if packet.get(k) is not None)
            if group==S1_DIAG and all(type(packet.get(k)) is int and 0<=packet[k]<=0xffffffff for k in group):
                # Same E0 packet only. Both map and release acquire the domain lock.
                calls=packet['map_calls']+packet['release_calls']
                if calls:
                    msg.append(f"s1_wait_us_per_call={1000*packet['lock_wait_ms']/calls:.2f}")
                    work=sum(packet[k] for k in ('update_us','publish_us','sync_us','validate_us'))
                    msg.append(f"s1_work_us_per_call={work/calls:.2f}")
            if group==CQ_WAIT and packet.get('cq_timed'):
                msg.append(f"cq_mean_us={packet['cq_elapsed_us']/packet['cq_timed']:.2f}")
            if 'completed_mask' in packet:
                msg.append(f"queues_used={bin(packet['completed_mask']).count('1')}")
        return ' '.join(msg)
    for line in lines:
        try:r=json.loads(line)
        except ValueError:
            ws_sample=None
            ws_gap=True
            continue
        if selected is not None:
            if 'devices' in r:
                if start is None and [0x1209, 1, selected] in (r['devices'] or []):
                    start=r['unix_ns']
                continue
            if r.get('entry')!=selected:continue
        elif start is None and r.get('devices')==[]:
            start=r['unix_ns']
        if not r.get('ep0') or not r.get('continuous'):
            if 'entry' in r:
                ws_sample=None
                ws_gap=True
            continue
        if start is None:start=r['unix_ns']
        if seconds is not None and r['unix_ns']-start>seconds*10**9:break
        if previous is not None and r['ep0'][0]['tick']<previous:break
        if entry!=r.get('entry'):
            # Milestones survive re-enumeration. Rates and queue evidence do not.
            first_io=last_io=e3=e7=e8=None
            ws_start=ws_sample=None
            ws_service=ws_covered=ws_light=0.0
            ws_commands=0
            temp_max=temp_at=ws_first=ws_last=ws_value=None
            temp_count=0
            metrics.clear()
            entry=r.get('entry')
        stamp=r['unix_ns']
        previous=r['ep0'][-1]['tick']
        if gui_flags:
            r['ep0']=[gui_milestones(x) for x in r['ep0']]
        if ws_start is None and any('WindowServer' in x.get('exec_seen',()) for x in r['ep0']):
            ws_start=stamp
        if ws_start is not None and 'surface_transferred' not in seen:
            # Use the last cumulative sample per USB batch. Reject counter resets,
            # clock changes and holes longer than the legacy 10 s sampling cycle.
            sample=next((x for x in reversed(r['ep0']) if 'ufs_ticks' in x),None)
            if sample:
                hz=sample['counter_hz']
                if ws_sample:
                    then,old=ws_sample
                    dt=(stamp-then)/1e9
                    ticks=sample['ufs_ticks']-old['ufs_ticks']
                    count=sample['ufs_commands']-old['ufs_commands']
                    if 0<dt<=10 and ticks>=0 and count>=0 and hz>0 and hz==old['counter_hz']:
                        ws_covered+=dt
                        ws_commands+=count
                        ws_service+=ticks/hz
                        if ticks/hz<0.05*dt:ws_light+=dt
                ws_sample=stamp,sample
        labels=[]
        for x in r['ep0']:
            # F1 gives the highest TSENS value at a worker sample, not a
            # battery, enclosure or continuous high-water measurement.
            if ('peak_deci_c' in x and x.get('perf_version')==0x40000
                    and not x.get('perf_error') and 0<=x['peak_deci_c']<=2047):
                temp_count+=1
                if temp_max is None or x['peak_deci_c']>temp_max:
                    temp_max,temp_at=x['peak_deci_c'],stamp
            if 'ws_ok' in x and 'ws_error' in x:
                value=x['ws_ok'],x['ws_error']
                if ws_gap or value!=ws_value or not 0<=stamp-ws_last<=10**10:
                    ws_first=stamp
                ws_value,ws_last=value,stamp
                ws_gap=False
            for group in groups:
                if group[0] in x:metrics[group[0]]=x
            if 'disk_pages' in x and 'demand_pages' in x:
                if last_io and (x['disk_pages']<last_io[1]['disk_pages'] or
                                x['demand_pages']<last_io[1]['demand_pages'] or stamp<last_io[0]):
                    first_io=None
                last_io=stamp,x
                if first_io is None:first_io=last_io
            if 'ufs_ticks' in x:e3=x
            if 'route_ticks' in x:e7=x
            if 'mcq_flags' in x:e8=x
            for key in ('surface_transferred','gpu_submitted','swap_retired'):
                if x.get(key) and key not in seen:labels.append(key);seen.add(key)
            for name in x.get('exec_seen',[]):
                if name not in seen:labels.append(name);seen.add(name)
        if labels:yield snapshot('+'.join(labels),stamp)
    if previous is not None:yield snapshot('last',stamp)
if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--usb-entry', type=int, help='only one registry entry, relative to USB appearance or first sample')
    ap.add_argument('--seconds',type=int,help='compare equal windows from --usb-entry appearance')
    ap.add_argument('--gui-flags',action='store_true',
                    help='also use EB and FB v1 GUI flags for first observed milestones')
    ap.add_argument('paths', nargs='+', type=Path)
    args=ap.parse_args()
    if args.seconds is not None and (args.seconds<=0 or args.usb_entry is None):
        ap.error('--seconds requires a positive duration and --usb-entry')
    if args.usb_entry is not None:
        print('USB',args.usb_entry,'(USB-relative)')
        print(*only_entry(args.paths,args.usb_entry,args.seconds,args.gui_flags),sep='\n')
    else:
        for p in args.paths:
            print(p.parent.name)
            print(*summarize(p,args.gui_flags),sep='\n')
