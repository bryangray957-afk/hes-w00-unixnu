"""Synthetic cumulative-counter comparisons without joining partial bursts."""
from pathlib import Path
import runpy,json,tempfile
summarize=runpy.run_path(str(Path(__file__).with_name('ufs-boot-summary.py')))['summarize']
with tempfile.TemporaryDirectory() as d:
    path=Path(d)/'samples'
    def row(t,entry,packets,ok=True):
        return dict(unix_ns=t*10**9,entry=entry,continuous=ok,ep0=packets)
    seq=[dict(unix_ns=10**9,devices=[]),
         row(2,1,[dict(tick=100,counter_hz=1000,ufs_ticks=100,ufs_commands=10)]),
         row(3,1,[dict(tick=200,route_ticks=80,service_ticks=100,total_reads=10,total_pages=40),
                  dict(tick=210,exec_seen=['WindowServer'])]),
         row(4,1,[dict(tick=220,exec_seen=['Finder'])],False),
         row(5,2,[dict(tick=230,exec_seen=['WindowServer','loginwindow'])]),
         row(6,3,[dict(tick=1,exec_seen=['Dock'])])]
    path.write_text('\n'.join(map(json.dumps,seq)))
    lines=list(summarize(path))
    assert len(lines)==3 and lines[0].startswith('WindowServer 2.0s')
    assert lines[1].startswith('loginwindow 4.0s') and lines[2].startswith('last 4.0s')
    assert 'scan_ms/batch=8.000 other_ms/batch=2.000' in lines[0]
print('Timing, partial burst, re-enumeration and tick reset OK')
with tempfile.TemporaryDirectory() as d:
    path=Path(d)/'io'
    def sample(t,pages):
        return row(t,1,[dict(tick=t,disk_pages=pages,demand_pages=pages//2)])
    seq=[sample(1,100),sample(3,1124)]
    path.write_text('\n'.join(map(json.dumps,seq)))
    assert 'physical_MiB/s=2.00 demand_MiB/s=1.00' in next(summarize(path))
    path.write_text('\n'.join(map(json.dumps,seq+[sample(4,5)])))
    assert 'MiB/s' not in next(summarize(path))
print('Physical and requested page rates, counter reset OK')
with tempfile.TemporaryDirectory() as d:
    path=Path(d)/'s1'
    def sample_s1(t,entry=1,ok=True):
        return row(t,entry,[dict(tick=t,map_calls=t,release_calls=100,lock_wait_ms=5611823,
                                 update_us=42,publish_us=10,sync_us=150,validate_us=265)],ok)
    path.write_text('\n'.join(map(json.dumps,[sample_s1(1),sample_s1(2,ok=False)])))
    assert ('map_calls=1 release_calls=100 lock_wait_ms=5611823 update_us=42 publish_us=10 '
            'sync_us=150 validate_us=265') in next(summarize(path))
    assert 's1_wait_us_per_call=55562603.96 s1_work_us_per_call=4.62' in next(summarize(path))
    for data in (dict(map_calls=1),dict(map_calls=0,release_calls=0),dict(map_calls=-1,release_calls=4)):
        record=dict(tick=1,lock_wait_ms=2,update_us=2,publish_us=3,sync_us=5,validate_us=8,**data)
        path.write_text(json.dumps(row(1,1,[record])))
        assert 's1_wait_us_per_call' not in next(summarize(path))
    path.write_text('\n'.join(map(json.dumps,[sample_s1(1),row(2,2,[dict(tick=2)])])))
    assert 'map_calls' not in next(summarize(path))
print('S1 milliseconds, disjoint stage times and re-enumeration OK')
with tempfile.TemporaryDirectory() as d:
    path=Path(d)/'cq'
    p=dict(tick=1,cq_mode=1,cq_hz=19200000,cq_timed=32,cq_requested_us=116,
           cq_elapsed_us=1601,cq_ge44=32,cq_fallbacks=0)
    path.write_text(json.dumps(row(1,1,[p])))
    assert 'cq_mean_us=50.03' in next(summarize(path))
    path.write_text(json.dumps(row(1,1,[dict(p,cq_timed=0)])))
    assert 'cq_mean_us' not in next(summarize(path))
with tempfile.TemporaryDirectory() as d:
    path=Path(d)/'samples'
    sample=dict(tick=10,ufs_ticks=100,ufs_commands=1,counter_hz=1000,
                tx_gear=5,rx_gear=5,tx_lanes=2,rx_lanes=2,surface_transferred=True)
    path.write_text('\n'.join(map(json.dumps,[row(1,1,[sample]),row(3,1,[dict(sample,tick=11,gpu_submitted=True)])])))
    lines=list(summarize(path))
    assert len(lines)==3 and lines[0].startswith('surface_transferred 0.0s')
    assert lines[1].startswith('gpu_submitted 2.0s') and 'tx=G5X2 rx=G5X2' in lines[1]
print('First surface, GPU submission and negotiated link OK')
with tempfile.TemporaryDirectory() as d:
    path=Path(d)/'queues'
    packets=[dict(tick=1,counter_hz=1000,ufs_ticks=500,ufs_commands=1),
             dict(tick=2,route_ticks=20,service_ticks=500,total_pages=256,total_reads=10),
             dict(tick=3,lock_ms=100,copy_ms=None),
             dict(tick=4,mac_depth=16,hw_queues=10),
             dict(tick=5,direct_pages=144,quarantine=0),
             dict(tick=6,scatter_pages=128,completed_mask=0x305,poll_commands=22,exec_seen=['Finder'])]
    path.write_text('\n'.join(map(json.dumps,[row(1,1,packets),row(2,2,[dict(tick=8,queue_peak=2)])])))
    first,last=summarize(path)
    for field in ('service_MiB/s=2.00','lock_ms=100','hw_queues=10','direct_pages=144','scatter_pages=128','queues_used=4'):
        assert field in first and field not in last
    assert 'copy_ms=' not in first and 'queue_peak=2' in last
print('Service rate, DMA, completion mask and re-enumeration isolation OK')
with tempfile.TemporaryDirectory() as d:
    path=Path(d)/'ws'
    def io(t,ticks,count,entry=1,hz=1000,ok=True,surface=False):
        return row(t,entry,[dict(tick=t,exec_seen=['WindowServer'],ufs_ticks=ticks,
                                  ufs_commands=count,counter_hz=hz,surface_transferred=surface)],ok)
    def report(*samples):
        path.write_text('\n'.join(map(json.dumps,samples)))
        return next(s for s in summarize(path) if s.startswith('surface_transferred'))
    line=report(io(1,0,0),io(2,49,4),io(3,99,8),io(4,100,9,ok=False),
                io(5,400,40),io(6,0,0),io(7,500,4,hz=2000),
                io(18,600,6,hz=2000),io(19,640,9,hz=2000,surface=True))
    for token in ('ws_to_surface_s=18.00','ws_sampled_s=3.00','ws_commands=11 ',
                  'ws_service_s=0.119','ws_light_s=2.00'):
        assert token in line,line
    assert 'ws_to_surface' not in report(io(1,10,1),io(2,50,2,entry=2,surface=True))
    line=report(io(1,10,1),io(2,50,2,entry=2),io(3,80,5,entry=2,surface=True))
    assert 'ws_to_surface_s=1.00' in line and 'ws_commands=3 ' in line
print('WindowServer to first surface, gaps, reset, threshold and USB isolation OK')
with tempfile.TemporaryDirectory() as d:
    path=Path(d)/'sampled'
    def packet(t,peak,ws=34,err=0,entry=1,ok=True):
        return row(t,entry,[dict(tick=t,perf_version=0x40000,perf_error=err,
                                peak_deci_c=peak,ws_ok=ws,ws_error=0)],ok)
    samples=[packet(1,841,33),packet(3,800),packet(8,510),packet(11,-1000),
             packet(14,2048),packet(16,999,err=1)]
    def end(*extra):
        path.write_text('\n'.join(map(json.dumps,samples+list(extra))))
        return list(summarize(path))[-1]
    assert 'tsens_samples=3 tsens_max_deci_c=841 tsens_max_s=0.00' in end()
    assert 'ws_ok=34 ws_error=0 ws_unchanged_s=13.00' in end()
    assert 'ws_unchanged_s=0.00' in end(packet(28,515))
    assert 'ws_unchanged_s=13.00 ws_last_s=15.00' in end(packet(18,900,ok=False))
    assert 'ws_unchanged_s=0.00' in end(packet(18,900,ok=False),packet(20,515))
    assert 'tsens_samples=1 tsens_max_deci_c=510' in end(packet(18,510,entry=2))
    assert 'ws_unchanged_s=0.00' in end(packet(18,510,entry=2))
print('Per-USB TSENS maximum, invalid temperatures and unchanged submit counters OK')
only_entry=runpy.run_path(str(Path(__file__).with_name('ufs-boot-summary.py')))['only_entry']
with tempfile.TemporaryDirectory() as d:
    one,two=(Path(d)/name for name in ('head','tail'))
    def seen(t,entry):
        return dict(unix_ns=t*10**9,devices=[[0x1209,1,entry]])
    one.write_text('\n'.join(map(json.dumps,[dict(unix_ns=10**9,devices=[]),io(5,4,1,1),
        dict(unix_ns=20*10**9,devices=None),seen(330,2),io(336,300,5,2)])))
    two.write_text('\n'.join(map(json.dumps,[seen(337,2),io(339,450,8,2,surface=True),
                                             seen(350,3),io(360,1,1,3)])))
    a,b,c=only_entry([one,two],2)
    assert a.startswith('WindowServer 6.0s') and b.startswith('surface_transferred 9.0s')
    assert 'ws_commands=3 ' in b and 'ws_service_s=0.150 ' in b and c.startswith('last 9.0s')
    assert not list(only_entry([one,two],4))
    assert next(only_entry([one,two],1)).startswith('WindowServer 0.0s')
    assert list(only_entry([one,two],2,5))==[]
    assert list(only_entry([one,two],2,6))[-1].startswith('last 6.0s')
    assert list(only_entry([one,two],2,9))==[a,b,c]
print('Silent boot, split read-only captures and USB-relative milestones OK')
with tempfile.TemporaryDirectory() as d:
    path=Path(d)/'busy'
    fb=dict(seq=36,tick=1,touch_events=0x700f)
    eb=dict(seq=96,tick=2,gui_bits=3)
    samples=[seen(1,1),row(2,1,[fb,dict(eb,seq=97)]),
             row(3,1,[eb]),row(4,1,[dict(fb,seq=164,tick=3,goodix_stage=3)],False),
             row(5,1,[dict(fb,seq=292,tick=4,goodix_stage=3)]),
             row(6,1,[dict(tick=5,exec_seen=['Finder','Dock'],gpu_submitted=True)])]
    path.write_text('\n'.join(map(json.dumps,samples)))
    assert next(only_entry([path],1)).startswith('gpu_submitted+Finder+Dock 5.0s')
    assert [' '.join(s.split()[:2]) for s in only_entry([path],1,gui_flags=True)]==[
        'WindowServer+loginwindow 2.0s','surface_transferred+swap_retired+Finder+Dock 4.0s',
        'gpu_submitted 5.0s','last 5.0s']
print('Opt-in EB/FB v1 milestones, missing DA, legacy and misplaced packets OK')
