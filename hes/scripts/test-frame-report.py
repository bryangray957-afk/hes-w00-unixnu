from pathlib import Path
import runpy
report=runpy.run_path(str(Path(__file__).with_name('frame-report.py')))['report']

def row(e, s):
    return f'{e} tick=1 #critical-82 MARK {s}\n'

press='TAP flip=41 submit_us=12000 latch_us=4000'
other='TAP flip=43 submit_us=3000 latch_us=1000'
timing='\n'.join(report([row(1,press),row(1,press),row(1,other),row(2,other)]))
one,two=timing.split('USB 2\n')
assert '2 个样本，中位数 10.00 ms，最长 16.00 ms' in one
assert '1 个样本，中位数 4.00 ms' in two
assert '按下到提交中位数 7.50 ms，提交到锁存中位数 2.50 ms' in one
assert '按下到提交中位数 3.00 ms，提交到锁存中位数 1.00 ms' in two
assert one.count('翻帧 41，按下到提交 12000 µs，提交到锁存 4000 µs，合计 16000 µs')==1
assert '无效的源帧关联记录' not in timing and '不能据此判定应用首窗时间' in timing
conflicts='\n'.join(report(row(1,m) for m in (press,press+'0',press,'TAP flip=3 submit_us=1',
    'TAP flip=4294967296 submit_us=1 latch_us=2','TAP flip=0 submit_us=0 latch_us=0')))
assert '跳过 4 条' in conflicts and '中位数' not in conflicts
print('Per-USB press, submit and latch timing, replay and conflicts OK')

trio='\n'.join(report([row(1,'TRIO 129 s=010 grid=1440/1436/1440 mid=1024/768/1024 diff=0/0/0'),
                        row(2,'TRIO 65 s=232 grid=12/1440/12 mid=0/1024/0 diff=0/0/0'),
                        row(3,'TRIO 257 s=101 grid=0/0/0 mid=0/0/0 diff=0/2464/0')]))
assert '第 127–129 帧，槽 010' in trio and '中央源帧明暗交替' in trio
assert trio.count('全屏源帧明暗交替')==1 and trio.count('三帧采样与副本一致')==1
assert '复制差异 0/2464/0' in trio
for bad in ('2 s=010','3 s=012','4294967296 s=010','3 s=413','3 s=00'):
    assert '相邻帧采样无效' in '\n'.join(report([row(1,'TRIO '+bad+' grid=1/0/1 mid=0/0/0 diff=0/0/1')]))
bands='\n'.join(report([row(1,'BAND 144 COPY lit=2560/2518/3200 edge=33/10/55 diff=2'),
                        row(1,'BAND 128 DIRECT lit=1/2/3 edge=1/2/3 diff=0'),
                        row(1,'BAND 256 COPY lit=2561/1/1 edge=1/0/0 diff=0'),
                        row(1,'BAND 32 DIRECT lit=2/0/0 edge=0/0/0 diff=1')]))
assert '差异 2/8320' in bands and '亮度跳变 1/2/3，直扫' in bands
assert bands.count('分区采样无效')==2

rows=list(report([
    row(1,'GOP copy=0 path=0 nonzero=384/384'),
    row(1,'GOP copy=1 path=2 src=0 dst=0 diff=0 rows=0 bg=0'),
    row(1,'PIX 1 raw=0 alpha=0 lit=0'),
    row(2,'USB REARM DISCONNECT'),
    row(2,'GEN 1 epoch=1 gen=2 sub=9 hw=8 sw=7 reset=0'),
    row(2,'PIX 1 raw=0 alpha=0 lit=0 peak=0 pitch=11520'),
    row(2,'PIX 2 raw=0 alpha=3317760 lit=0 peak=0 pitch=11520'),
    row(2,'PIX 3 raw=1 alpha=0 lit=0 peak=0 pitch=11520'),
    row(2,'PIX 4 raw=1 alpha=0 lit=1 peak=255 pitch=11520'),
    row(2,'BOX 5 xy=1408,2272-1439,2303 rgb=ffffff other=16'),
    row(2,'BOX 6 xy=0,0-1440,2303 rgb=ffffff other=0'),
    row(2,'BOX 7 xy=20,10-19,11 rgb=ffffff other=0'),
    row(2,'BOX 8 xy=0,0-0,0 rgb=ff0000 other=0'),
    row(2,'BOX 9 xy=0,0-0,0 rgb=ff0000 other=1'),
    row(2,'BOX 10 xy=20,'),
    row(2,'PIX 5 raw=271 alpha=3317760 lit=271 peak=255 pitch=11520'),
    row(2,'PIX 6 raw=3317761 alpha=0 lit=1 peak=1 pitch=11520'),
    row(2,'HANG 1 fence=9 reason=0 cp=0 hook=0')]))
before='\n'.join(rows[:rows.index('USB 2')])
assert '384 点抽样' in before and '不完整' in before and '无法判断' in before and 'RGBA' not in before
after='\n'.join(rows[rows.index('USB 2'):])
assert '范围 32×32' in after and '另有 16 个' in after and '范围 1×1' in after
assert after.count('非黑区域数据异常')==3 and '非黑区域记录不完整' in after
assert '非黑占比 0.0082%' in after and '超过面板面积' in after
assert 'USB REARM DISCONNECT' in after and 'REARM' not in before
assert all(s in after for s in ['RGBA 均为零','Alpha 有非零位','转换后全黑','非黑 1  峰值 255','hw=8 sw=7','HANG 1'])
assert list(report([]))==['未收到画面记录。']
print('Frame report checked mixed generations, truncation, sparse RGB, alpha and GPU stalls')
stall='HANG 1 fence=9 reason=0 cp=0 hook=0'
evidence=['GOP timeout n=8 target=a/0 done=8/0 frame=64',
          'SRC 64 pending f=2 target=9/0 done=8/0',
          'IRQ 64 n=7 seen=900000 fatal=800000 cp=0 prot=0 mask=335283c2',
          'PIX 64 raw=0 alpha=0 lit=0 peak=0 pitch=11520']
def summary(msgs,entry=1):
    return [s for s in report([row(entry,stall)]+[row(1,msg) for msg in msgs]) if '挂起检测' in s]
assert len(summary(evidence))==1 and 'fence 9' in summary(evidence)[0]
assert not summary(evidence,2)
for old,new in [('fatal=800000','fatal=0'),('f=2','f=3'),('target=9','target=a'),
                ('raw=0','raw=1'),('done=8','done=9'),('IRQ 64','IRQ 63')]:
    assert not summary([msg.replace(old,new) for msg in evidence])
print('HES hang correlation, source fence, mask, mismatch and session isolation passed')
ptr='RING 1 rp=7ff/2 wp=20 br=88/0 bv=0/0'
span='BOUNDS 1 f=9 start=7d8 body=7ff tail=3 end=20 flags=5'
def positions(h=stall,r=ptr,b=span,instance=1):
    return [s for s in report([row(1,h),row(1,r),row(instance,b)]) if '读指针' in s]
assert 'BR 读指针在任务，BV 读指针在任务' in positions()[0]
assert 'BR 读指针在前导，BV 读指针在收尾' in positions(r=ptr.replace('7ff/2','7d9/3'))[0]
assert 'BR 读指针在末端，BV 读指针在范围外' in positions(r=ptr.replace('7ff/2','20/21'))[0]
assert not positions(b=span.replace('f=9','f=a')) and not positions(instance=2)
assert not positions(h=stall.replace('cp=0','cp=1')) and not positions(b=span.replace('1 f','3 f'))
assert not positions(b=span[:-1]) and not positions(r=ptr.replace('7ff','ffffffff'))
assert not positions(b=span.replace('tail=3','tail=23'))
print('HES read pointer boundaries, wrap, capture errors and session mismatch passed')
def writebacks(t='TS 1 f=9 bv=9 final=8',entry=1,h=stall,b=span):
    return [s for s in report([row(1,h),row(entry,t),row(1,ptr),row(1,b)]) if '写回值' in s]
assert 'BV 已到目标' in writebacks()[0]
assert '两项均未到目标' in writebacks('TS 1 f=9 bv=8 final=8')[0]
assert '最终值已到目标' in writebacks('TS 1 f=9 bv=9 final=9')[0]
assert not writebacks(entry=2) and not writebacks(h=stall.replace('cp=0','cp=1'))
assert not writebacks(b=span.replace('flags=5','flags=1'))
for bad in ['3 f=9 bv=9 final=8','1 f=8 bv=8 final=8','1 f=9 bv=a final=8','1 f=9 bv=9 final=']:
    assert not writebacks('TS '+bad)
print('BV/final timestamp checks passed, including invalid, missing and cross-session data')

# Synthetic HWS probe via actual 4x24-byte USB fragments and CRC decoder.
import json, zlib, watch190
summarize=runpy.run_path(str(Path(__file__).with_name('boot-events.py')))['summarize']
fw='HWS FW core=50030030 hfi=20070001'
step='HWS step=11 ack=9 rc=0 tx=b00b86 rx=485 data=1 st=0'
mem='HWS MEM n=1 kind=1 flags=3f bytes=8192 align=c0c'
job='HWS JOB rd=12 eop=1 result=5e9a8401 power=9 retire=0'
def probe_rows(messages=(fw,step,mem,job)):
    seq=0
    for idx,msg in enumerate(messages,1):
        buf=('MARK '+msg).encode().ljust(96,b'\0')
        for i in range(4):
            words=[0xdd000243,seq,100+seq,0xc0000000+4*idx+i]
            body=('HES243-'+''.join('%08X'%w for w in words)+buf[i*24:i*24+24].hex().upper()+'-').encode()
            pkt=body+b'%08X'%zlib.crc32(body)
            yield json.dumps(dict(entry=3,ep0=[watch190.decode_d9(pkt)]))
            seq+=1
packets=list(probe_rows())
render_job='GMU job f=9 ib=1 ts=7 rd=84 eop=7 ret=7 rc=0'
render=[fw,step,mem,job,'GMU render adopted','GMU vm probe ok','GMU issue f=9 ws=1 ib=1 dw=823',render_job]
summary='\n'.join(report(summarize(probe_rows(render))))
assert '独立进程页表验证通过' in summary and 'dw=823' in summary and render_job in summary
assert '未确认完成' not in summary and '此实验未测试' not in summary
assert 'WindowServer 围栏 9 已完成' in summary
first=row(1,render[-2])
done=row(1,render_job)
ccu='GMU ib1 f=9 rc=0 st=0 seen=823 ccu=2/0/0 tail=TICWM'
def sample(text,entry=1):
    return '\n'.join(report([first,row(entry,text),done]))
assert '含 A840 缓存配置 2 次' in sample(ccu)
assert '含非 A840' in sample(ccu.replace('2/0/0','1/1/0'))
assert '未见直接' in sample(ccu.replace('2/0/0','0/0/0'))
for key,value in [('823','822'),('rc=0','rc=e00002ca'),('st=0','st=2')]:
    assert '不能判断缓存配置' in sample(ccu.replace(key,value))
assert '含 A840' not in sample(ccu,2)
assert '含 A840' not in sample(ccu[:-5])
stall=row(1,'GMU stop stage=10 rc=10 rx=0 st=0 wr=12 fsr=400 sop=1')
pipe='GMU pipe=1 left=10 init=337 inner=0 sqe=1 hw=0'
snapshot='\n'.join(report([stall,row(1,pipe),row(1,pipe.replace('pipe=1','pipe=2'))]))
assert 'SOP 为 1' in snapshot and snapshot.count('剩余 16 字，初始 823 字')==2
assert 'BR 管线' in snapshot and 'BV 管线' in snapshot
assert 'BR 管线' not in '\n'.join(report([stall,row(2,pipe)]))
for incomplete in ([first], [done,first], [first,row(2,render_job)], [first,first,done],
        [first,row(1,render_job.replace('ib=1','ib=2'))], [first,row(1,'GMU stop stage=10 rc=9'),done],
        [row(1,render[-2].replace('ws=1','ws=0')),done]):
    assert '围栏 9 已完成' not in '\n'.join(report(incomplete))
assert '尚无配对' in '\n'.join(report([first]))
assert '写回值已核对' in '\n'.join(report([row(1,'GMU private VM write verified'),row(1,'GMU vm probe ok')]))
for change in ('ret=6','rc=10','eop=6','rd=85','ib=161'):
    k=change.split('=')[0]
    broken=' '.join(change if token.startswith(k+'=') else token for token in render_job.split())
    summary='\n'.join(report(summarize(probe_rows(render[:-1]+[broken,'GMU stop stage=10 rc=10']))))
    assert '围栏 9 未确认完成' in summary and '已停止提交' in summary
assert '未发布 Metal' in '\n'.join(report([row(1,'GMU vm probe failed')]))
assert '单任务通过' in '\n'.join(report(summarize(packets)))
for i in (0,3,5,12,15):
    assert '单任务通过' not in '\n'.join(report(summarize(packets[:i]+packets[i+1:])))
data='\n'.join([row(1,x).strip() for x in (fw,step,mem,job)])
for a,b in [('rd=12','rd=0'),('eop=1','eop=0'),('result=5e9a8401','result=0'),
            ('ack=9','ack=7'),('power=9','power=4'),('20070001','50030030'),
            ('st=0','tx=0'),('1 tick=1 #critical-82 MARK HWS JOB','2 tick=1 #critical-82 MARK HWS JOB')]:
    assert a in data and '单任务通过' not in '\n'.join(report(data.replace(a,b).splitlines()))
assert '单任务通过' not in '\n'.join(report((data+'\n'+data).splitlines()))
assert '内存请求' in '\n'.join(report([row(2,step.replace('step=11','step=5').replace('rc=0','rc=2'))]))
csw='CSW phase=8 err=0 tables=3 pages=319 domain=0 probe=0 q=0'
bind='CSW bind rc=0 count=1'
verified='CSW trusted window verified'
# Replay the actual interleaving. Keep each CSW observation independent
# of HWS completion if a USB fragment is lost.
messages=[f'CSW phase={n}' for n in range(4,9)]+[csw,fw,bind,verified,step,mem,job]
full=list(probe_rows(messages))
trace='\n'.join(report(summarize(full)))
assert '范围回读一致' in trace and '单任务通过' in trace
for msg in (csw,bind,verified):
    for i in range(4):
        k=messages.index(msg)*4+i
        partial='\n'.join(report(summarize(full[:k]+full[k+1:])))
        assert '范围回读一致' not in partial
seq=[row(3,m) for m in (csw,bind,verified)]
assert '范围回读一致' in '\n'.join(report(seq))
for bad in [seq[:2],seq[:2]+[row(4,verified)],seq+seq,seq[::-1],seq+[row(3,'CSW domain lost')],
            [row(3,bind)]+seq,[row(3,'CSW trusted window failed')]+seq]:
    assert '范围回读一致' not in '\n'.join(report(bad))
failure=csw.replace('err=0','err=10').replace('probe=0 q=0','probe=8 q=1')
stopped='\n'.join(report([row(3,failure)]))
assert '逐页检查' in stopped and '隔离' in stopped and '范围回读一致' not in stopped
lost='\n'.join(report(summarize(full[:12])))
assert '第 6 步（移交上下文缓冲区）开始' in lost and '未收到完整结果' in lost
assert '范围回读一致' not in lost and '单任务通过' not in lost
assert '提前停止' in '\n'.join(report([row(3,'HWS maps failed'),row(3,'HWS GMU not ready')]))
stop=row(3,'HWS step=5 ack=4 rc=2 tx=70010a rx=d00b14 data=0 st=0')
secure='HWS MEM n=7 kind=5 flags=1007 bytes=1306624 align=0'
assert '安全特权上下文' in '\n'.join(report([stop,row(3,secure)]))
for bad in [row(4,secure),row(3,secure.replace('1007','7')),row(3,secure[:-3])]:
    assert '安全特权上下文' not in '\n'.join(report([stop,bad]))
print('HWS USB packet reassembly, incompleteness, failures, writeback and session boundaries OK')

burst='HWS BURST n=96 sent=96 ok=96 bad=0 wr=140'
last='HWS JOB rd=140 eop=96 result=5e9a8460 power=9 retire=96'
def batch(lines):
    return '\n'.join(report(summarize(probe_rows(lines))))
ordered=[fw,burst,step,mem,last]
assert '连续 96 个任务通过' in batch(ordered)
for old,new in [('retire=96','retire=95'),('sent=96','sent=9'),('bad=0','bad=85'),
                ('wr=140','wr=141'),('8460','8401'),('eop=96','eop=9'),('rd=140','rd=12')]:
    assert '任务通过' not in batch([s.replace(old,new) for s in ordered])
for bad in [ordered[1:],ordered[:-1],[fw,step,mem,last],ordered+ordered,[fw,step,burst,last]]:
    assert '任务通过' not in batch(bad)
fail=[fw,'HWS BURST n=96 sent=9 ok=8 bad=9 wr=108',step.replace('rc=0','rc=13'),mem,
      'HWS JOB rd=108 eop=9 result=0 power=9 retire=9']
assert '序号为 9' in batch(fail) and '任务通过' not in batch(fail)
print('96-job HWS USB summary, missing fragments, wrap and failure handling passed')
render_status=report.__globals__['render_status']
late='GMU late n=128 ts=1 wr=12 rd=0 sop=1 eop=0'
stop='GMU stop stage=10 rc=10 rx=0 st=0 wr=12 fsr=400 sop=1'
summary=' '.join(render_status(['GMU edge f=4 pre=4 post=0 wr=20',stop,late+' pre=4 post=0']))
assert '后标记 0' in summary and '前后标记 4/0' in summary
assert '前后标记' not in ' '.join(render_status([stop,late]))
assert '超时复查' not in ' '.join(render_status([late]))
fetch='GMU fetch pipe=1 part=post state=10'
observed=' '.join(render_status([stop,fetch,'GMU bridge=ab context=10']))
assert 'BR 管线 IB1 基址比对结果为后标记' in observed and 'CP2GMU 状态 0xab' in observed
assert '后标记' not in ' '.join(render_status([fetch]))
assert '不完整' in ' '.join(render_status([stop,fetch[:-2]]))

def pix(e,n,k):
    return row(e,f'PIX {n} raw={k} alpha=3317760 lit={k} peak={255 if k else 0} pitch=11520')
changes=list(report([pix(1,7,271),pix(1,8,0),pix(1,16,12),pix(2,1,0),
                     row(2,'PIX 2 raw=0'),pix(2,3,271),pix(3,8,0)]))
assert [x for x in changes if ' → ' in x]==[
    '复制 7 → 8 非黑像素 271 → 0，原始 RGB 非零像素 0。',
    '复制 8 → 16 非黑像素 0 → 12，原始 RGB 非零像素 12，中间复制未完整采样。']

tiles=list(report([
    row(1,'ROWS 32 audit=1 us=13000/12000'),
    row(1,'ROWS 33 audit=0 us=4500/5123'),
    row(1,'TILE 32 src=ffffffff0000000000000000 dst=f000f000f000f000f000f000'),
    row(1,'TILE 33 src=fff dst=f'),
    row(1,'ROWS 35 audit=0 us=4500/'),
]))
assert any('带统计转换' in x and '25000 µs' in x for x in tiles)
assert any('常规转换' in x and '9623 µs' in x for x in tiles)
assert any('10/24' in x for x in tiles)
assert tiles.count('  ffff  f000')==2 and tiles.count('  0000  f000')==4
assert '分区亮度记录不完整' in tiles and '分段计时记录不完整' in tiles
present=list(report([row(1,'PRESENT 32 staged=1 us=9099'),row(1,'PRESENT 33 staged=0 us=12'),row(1,'PRESENT 34 staged=1 us=')]))
assert any('暂存帧写入显存及屏障 9099' in x for x in present)
assert any('末尾屏障 12' in x for x in present)
assert '显存写入计时不完整' in present
diff=list(report([row(1,'DIRTY 1 bytes=13271040'),row(1,'DIRTY 2 bytes=0'),
                  row(1,'DIRTY 3 bytes=65'),row(1,'DIRTY 4 bytes=13271104'),
                  row(1,'GMU clip f=9 mask=f sc=0/8ff059f vp=0/13200bf'),
                  row(1,'GMU clip f=10 mask=3 sc=0/8ff059f vp=0/0')]))
assert any('100.00000%' in x for x in diff)
assert any('复制 2 写入显存 0 字节' in x for x in diff)
assert diff.count('显存写入量记录无效')==2
assert any('1440×2304' in x and '192×307' in x for x in diff)
assert any('视口裁剪 未知' in x for x in diff)

dpu='\n'.join(report(row(7,'DPU '+s) for s in (
    'START 2 1 1','VSYNC a 1 fffffffe','FP16 b 1 3f','ZERO c 2 40',
    'TE_FAIL 1 2 3','TIMER 0 1 2','ROLLBACK 0 1 2','LOST 1 2 3')))
for token in ('地址转换就绪 1','同步通知 10 来源为面板时间戳','换帧 11 CPU 缓冲区 BGRA 直扫',
              '换帧 12 BGRA 零拷贝','尝试接口帧计数器','回退软件定时器','未确认回退','停止切换'):
    assert token in dpu,token
for msg in ('START 2 1 1','ZERO 0 3 4','ZERO a 0 4','ZERO 1 2','FP16 1 2 3'):
    assert '零拷贝' not in '\n'.join(report([row(8,'DPU '+msg)]))
halfscan='\n'.join(report(row(9,'DPU '+s) for s in (
    'HALF 1 23fff 3010002','INPUT 1 2d00 1950000','RGBA16 1 2 123','FP16 2 0 124')))
assert 'FP16 原页零拷贝' in halfscan and '行距 11520' in halfscan and 'CPU 缓冲区 BGRA 直扫' in halfscan
for msg in ('HALF 1 23fff 3010002','INPUT 1 2d00 1950000','RGBA16 1 0 123','RGBA16 0 2 1','RGBA16 1 2'):
    assert '原页零拷贝' not in '\n'.join(report([row(9,'DPU '+msg)]))
print('DPU direct RGhA, converted FP16, BGRA and fallback decoding OK')
for msg,expected in (
    ('MODE result=1 rw=1 pages=4194304 ms=114','恢复已有卷'),
    ('MODE result=5 rw=0 pages=4194304 ms=2930','预留区有非零内容'),
    ('MODE result=5 rw=1 pages=4194304 ms=0','记录无效'),
    ('CHECK pages=4194433 ms=8390','4194433/4194433'),
    ('ACTIVE direct=0 cache=0 stages=0 state=0','临时内存盘'),
    ('ACTIVE direct=1 cache=1 stages=16 state=2','设备已接入 UFS'),
    ('ACTIVE direct=1 cache=1 stages=16 state=5','记录无效'),
    ('IO ok=1 k=2 n=4 pages=0 us=3 max=2','刷新 本次成功'),
    ('IO ok=0 k=1 n=4 pages=11 us=9 max=7','写 本次失败')):
    assert expected in '\n'.join(report([row(1,'DATA '+msg)])),msg
for status,expected in enumerate(('匹配，挂载状态见 DATA ACTIVE','未识别','校验失败','种子不匹配','读取失败','区域占用情况未知','未就绪')):
    assert expected in '\n'.join(report([row(1,'STORE RO status='+str(status))]))
for invalid in ('','7','00','0 trimmed'):
    assert '探测记录无效' in '\n'.join(report([row(1,'STORE RO status='+invalid)]))
print('Storage probe outcome and malformed message checks OK')
samples='\n'.join(report([row(1,'SCAN 64 RGhA corner=84 grid=0'),
                          row(2,'SCAN 1 BGRA corner=4096 grid=3236')]))
assert '左上角 84/4096，其他区域 0/3236' in samples
assert '4096/4096，其他区域 3236/3236' in samples
assert samples.count('零命中不能证明')==2
for bad in ('0 RGhA corner=5 grid=2','3 RGhA corner=4097 grid=2','4 BGRA corner=0 grid=3237','2 BGRA corner=4'):
    assert '抽样无效' in '\n'.join(report([row(1,'SCAN '+bad)]))
print('Direct source counts, upper bounds, truncation and USB isolation OK')
checks=['GEN 32 epoch=66 gen=a sub=86 hw=86 sw=0 reset=0',
        'IRQ 32 n=0 seen=0 fatal=0 cp=0 prot=0 mask=33d283c2',
        'PIX 32 raw=84 alpha=3317760 lit=84 peak=255 pitch=11520',
        'DPU PRESENT 32 ok=1 us=15144']
joined=[row(1,s) for s in checks]
summary='\n'.join(report(joined))
assert '提交和完成序号均为 134' in summary and '送显前非黑 84/3317760' in summary
async_rows=joined[:-1]+[row(1,checks[-1]+' polls=14 yield_us=1740')]
assert '送显前非黑 84/3317760' in '\n'.join(report(async_rows))
for old,new in [('reset=0','reset=1'),('fatal=0','fatal=3'),('hw=86','hw=85'),
                ('ok=1','ok=0'),('lit=84','lit=85'),('PIX 32','PIX 31')]:
    assert '送显前非黑' not in '\n'.join(report([s.replace(old,new) for s in joined]))
for bad in (joined+joined[:1],joined[:-1],joined[::-1],joined[:2]+[row(2,s) for s in checks[2:]]):
    assert '送显前非黑' not in '\n'.join(report(bad))
print('GPU generation, IRQ, full-frame audit and matching DPU commit OK')

# A late writer that did complete, another backing in slot 0, then the
# first backing again. The DPU slot alone never identifies a surface.
raw=[
    'HOLD 95 1 c 2 9/0 8/0',
    'FLOW 95 2 4 9/0 9/0 0 150c','TAP 95 2 8/0 9 13210 1 1216/0/0',
    'FLOW 96 3 7 0/d a/d 0 1500','TAP 96 3 a/d d 20af 0 6/0/0',
    'FLOW 97 2 5 b/0 b/d 0 1500','TAP 97 2 a/d d 13210 1 1216/0/0',
]
def joined_flow(lines):
    return '\n'.join(report(row(8,line) for line in lines))
joined=joined_flow(raw)
hint='第 95–97 帧在已记录写入完成后仍出现明暗交替'
assert hint in joined and '暂缓第 95 帧，Surface 2，初查就绪' in joined
assert '第 96 帧 Surface 3，代次 7' in joined and '源摘要 000020af' in joined
for old,new in [('0/d a/d','0/d a/c'),('TAP 96 3','TAP 96 2'),('6/0/0','6/0/1'),
                ('d 0 1500','d 1 1500'),('6/0/0','1441/0/0'),('6/0/0','6/1025/0'),
                ('6/0/0','6/0/2465'),('0 1500','0 1d00'),('6/0/0','6/0/'),
                ('d 20af','d 123456789'),('FLOW 96','FLOW 4294967296')]:
    damaged=joined_flow([m.replace(old,new) for m in raw])
    assert hint not in damaged,(old,new,damaged)
    if new=='0/d a/c':assert '读取时写入未完成' in damaged
    if new=='0 1d00':assert '写入覆盖不完整' in damaged
assert hint not in joined_flow(raw+raw[3:4])
assert hint not in joined_flow(raw[:3]+list(reversed(raw[3:5]))+raw[5:])
assert hint not in '\n'.join(report(row(9 if i==4 else 8,m) for i,m in enumerate(raw)))
assert '已记录的写入完成' in joined_flow(['FLOW 2 a 1 fffffffd/0 1/0 0 1500','TAP 2 a 1/0 1 ab 0 0/0/0'])
assert '读取时写入未完成' in joined_flow(['FLOW 2 a 1 1/0 fffffffd/0 0 1500','TAP 2 a 1/0 1 ab 0 0/0/0'])
assert '写入覆盖不完整' in joined_flow(['FLOW 2 0 0 0/0 0/0 0 1000','TAP 2 0 0/0 0 ab 0 0/0/0'])
rt='RT 96 3 1/d 4 40 2/0/0 fff 62 2d00 0/8ff059f'
mix='MIX 96 3 1/d 780/780 1 4 8ff059f/8ff059f'
before=raw[3:5]
check='首个直接绘制前'
assert check in joined_flow(before+[rt,mix])
assert check not in '\n'.join(report([row(1,v) for v in before+[rt]]+[row(2,mix)]))
for extra in ([rt],[mix],[mix,rt],[rt,rt,mix],[rt,mix,mix],[rt,mix[:-8]],
              [rt.replace('1/d','1/a'),mix.replace('1/d','1/a')],[rt,mix.replace('1/d','0/d')],
              [rt,mix.replace('96 3','96 1')],[rt.replace('96 3','96 1'),mix],
              [rt.replace(' 40 ',' 2001 '),mix],[rt.replace(' fff ',' 0 '),mix],
              [rt,mix.replace('780/780','788/780')],[rt.replace(' 2d00 ',' 2d01 '),mix]):
    assert check not in joined_flow(before+extra),extra
assert check not in joined_flow([rt,mix]+before)
assert check not in joined_flow([before[0].replace('1500','1d00'),before[1],rt,mix])
assert '混合 RB/SP ?/?' in joined_flow(before+['RT 96 3 1/d 4 40 2/0/0 f 62 2d00 0/8ff059f',
                                               'MIX 96 3 1/d 0/0 0 0 0/0'])
assert '未见直接绘制' in joined_flow(before+['RT 96 3 1/d 4 4 0/1/0 0 0 0 0/0'])
for i,status in enumerate(['命令流超出采样范围','命令缓冲不可读','命令流解析不完整'],1):
    assert status in joined_flow(before+[f'RT 96 3 1/d {i} 40 0/0/0 0 0 0 0/0'])
print('Frame, binding, submit, completion and source digest correlation with wrap and loss OK')

rate='\n'.join(report(row(7,'DPU '+s) for s in ('HOST 1f5 14000000 4','HERTZ 3c 1 78','RATE 78 0 0','RATEBACK 1 3c 0')))
for token in ('DSI0 控制 0x1f5','初测 60','复测 120','合成目标 120 Hz','复测 60'):
    assert token in rate,token
def rate_report(*marks):
    return '\n'.join(report(row(7,'DPU '+s) for s in marks))

diag=rate_report('FIFOCFG 30006 0 0','IDLEWAIT 5 0 a')
assert 'FIFO 控制 0x30006' in diag and '等待空闲 10 ms，主机状态 0x5 → 0x0' in diag
ok=rate_report('DCSSEQ f f 0','RATECHECK 3c 78 78','RATE 78 0 0')
assert '指令完成 15/15' in ok and '两轮均测得 120 Hz' in ok and '合成目标 120 Hz' in ok
mixed=rate_report('RATECHECK 3c 78 3c','DCSSEQ d d 0','RATEBACK 1 3c f','RATE 3c 0 0')
assert '两轮复测 120 / 60 Hz，两轮未同时确认' in mixed and '已测得 60 Hz' in mixed and '合成目标 60 Hz' in mixed
partial=rate_report('DCSSEQ f 5 8','DCSSEQ d 0 8','RATEBACK 0 0 5','RATE 3c 0 0')
assert '指令完成 5/15' in partial and '未确认恢复 60 Hz' in partial and '已测得' not in partial
assert '未确认恢复' in rate_report('RATEBACK 1 78 f')
assert '两轮复测 未知 / 120 Hz，两轮未同时确认' in rate_report('RATECHECK 3c 0 78')
assert '两轮均测得' not in rate_report('RATE 78 0 0','RATECHECK 3c 78 99')
assert '两轮均测得 165 Hz' in rate_report('RATECHECK 3c a5 a5')
assert '两轮复测 165 / 120 Hz，两轮未同时确认' in rate_report('RATECHECK 3c a5 78')
print('HD224 rate reporting: dual TE, partial sequences, rollback and missing evidence OK')
