from pathlib import Path
from runpy import run_path
timeline=run_path(str(Path(__file__).with_name('login-display-report.py')))['timeline']
panic='22 PANIC Invalid kernel stack pointer (probable overflow). at pc 0xfffffff00bca00f0, lr 0xb5f0c0b00b8cda7c (saved state: 0)'
assert '疑似栈溢出' in '\n'.join(timeline([panic]))
assert '疑似栈溢出' not in '\n'.join(timeline([panic.replace('overflow','corruption or early boot')]))
slow='22 PANIC preemption disable timeout exceeded: gross 7.361 ms, net 7.160 ms >= 5.0 ms (start: 5726576231, end: 5726752906)'
assert '净时长 7.160 毫秒，阈值 5.000 毫秒' in '\n'.join(timeline([slow]))
assert '净时长 7.009 毫秒' in '\n'.join(timeline([slow.replace('7.160','7.9')]))
trace='22 tick=1 PREEMPT count=1 first_net=171840 first_gross=176675 bt=00000000/08110000/08f03c0c resume=0bcac410'
traces=[trace,trace,trace.replace('count=1','count=4'),trace.replace('22 tick','23 tick')]
out='\n'.join(timeline(traces))
assert out.count('禁止抢占超限')==3 and out.count('超限 4 次')==1
assert '首次净时长 7.160 毫秒，总时长 7.361 毫秒，恢复点 0x0bcac410' in out
for value in ('119999','176676','240000'):
    assert not list(timeline([trace.replace('171840',value)]))
assert not list(timeline([trace.replace('0bcac410','0bcac411')]))
irq_report=run_path(str(Path(__file__).with_name('hes_irq_site.py')))['report']
no_sites=trace.split('bt=')[0]+'bt=00000000/00000000/00000000 resume=00000000'
assert len([s for s in irq_report(None,[no_sites]*5) if '禁止抢占超限' in s])==1
lines=[
 '11 tick=3 #critical-1 EXEC 29 WindowServer',
 '11 tick=4 #critical-2 MARK SCAN 64 RGhA corner=84 grid=0',
 '22 tick=4 #priority-7 EXEC 5 Finder',
 '11 GAP 7 -> 10',
 '11 tick=9 #critical-4 REASON 7 usermanagerd failed assertion: _gPersonaManager != nil',
 '22 tick=10 #critical-2 MARK DPU RGBA16 40 3 4f',
 '11 tick=11 #priority-9 EXIT 7 usermanagerd status=0 sig=6 ns=2 code=6',
 '22 tick=12 #critical-3 MARK STORE RO status=5',
 '22 tick=13 #critical-4 MARK PIX 32 raw=1 alpha=3 lit=5 peak=255 pitch=11520',
 '22 tick=14 #critical-5 MARK PIX 33 raw=1 alpha=3 lit=1 peak=255 pitch=11520',
 '11 tick=12 #critical-5 MARK SCAN 8 BGRA corner=4097 grid=3',
 "22 tick=15 DESKTOP {'store_check': 5, 'persist_state': 0, 'write_pages': 0, 'syncs': 0, 'io_errors': 0, 'gpu_submissions': 12, 'gpu_busy_pct': 0} (gpu_submissions excludes WindowServer)",
]
a,b='\n'.join(timeline(lines)).split('USB 22，')
assert '左上角 84/4096' in a and '抽样无效' in a and '空值断言' in a and '信号 6' in a
assert '7 → 10' in a and '未采到 Finder、Dock' in a and '峰值' not in a
assert 'Finder 启动' in b and '未采到 Dock' in b and '峰值 12' in b
assert '区域占用情况未知' in b and '换帧 64 FP16 原页零拷贝' in b
assert '转换帧 32' not in b and '转换帧 33' in b and '空值断言' not in b
print('Login/display timeline: USB isolation, missing events, direct scan, invalid records and storage OK')
flags="11 tick=14 {'seq': 17, 'exec_seen': ['Finder', 'untrusted'], 'exit_seen': ['loginwindow']}"
result='\n'.join(timeline([flags,flags,"11 tick=15 MOUNT {'dropped': 125}", "11 tick=16 MOUNT {'dropped': 0}", "11 tick=17 {'seq': bad}"]))
assert result.count('累计启动标志 Finder，退出标志 loginwindow')==1
assert '未采到 Dock' in result and 'untrusted' not in result and '峰值 125' in result
print('Cumulative flags, invalid snapshot and queue loss OK')
sample=next(x for x in lines if ' DESKTOP ' in x)
def counters(w,s):
    return sample.replace("'write_pages': 0",f"'write_pages': {w}").replace("'syncs': 0",f"'syncs': {s}")
out='\n'.join(timeline([sample.replace("'store_check': 5","'store_check': 255"),sample,counters(2,0),counters(5,3),counters(42,6),counters(1<<32,7)]))
assert '无探测结果' in out and '区域占用情况未知' in out and '快照数值越界' in out
assert '写入页 2，同步 0' in out and 'Data 计数峰值 写入页 42，同步 6，错误 0' in out
print('E4 missing probe and counter-only changes OK')
blank="11 tick=20 {'seq': 19, 'blank_fill': True, 'exec_seen': ['WindowServer','loginwindow','Dock','Finder'], 'exit_seen': []}"
mark="11 tick=19 #critical-446 MARK initial blank fill"
result='\n'.join(timeline([mark,blank,blank,blank.replace('11 tick','12 tick')]))
assert result.count('黑色填充')==1 and result.count('首次观测到清屏标志')==1
assert '未采到' not in result and result.count('Finder、Dock')==2
print('Blank swap marker and cumulative GUI flags OK')
clock='11 tick=44 BOOT CLOCK ws_ok_ms=207575 ws_error_ms=NA surface_ms=207855 retired_ms=207855 lock_ms=8248 copy_ms=1'
events=['11 tick=10 #critical-12 MARK '+s for s in ('WS FIRST METHOD','WS SUBMIT BEGIN','DEXT COPY OK','THP FAIL phase=2 spi=-1')]
out='\n'.join(timeline(events+[clock.replace('207855','100'),clock,clock,clock.replace('11 tick','12 tick')]))
assert out.count('280 ms')==2 and 'WS FIRST METHOD' in out and 'DEXT COPY OK' in out and 'phase=2 spi=-1' in out
print('WS device clock, DEXT and touch failure markers OK')
touch=['11 tick=52 #critical-24 MARK THP '+s for s in ('RESIZED','BASELINE','CONTACT')]
out='\n'.join(timeline(touch))
assert all('THP '+s in out for s in ('RESIZED','BASELINE','CONTACT'))
pair='11 tick=55 #critical-28 MARK THP PAIRED'
assert '首条触点记录早于配对记录' in '\n'.join(timeline(touch+[pair,touch[-1]]))
assert '首条触点记录晚于配对记录' in '\n'.join(timeline([pair]+touch))
assert '首条触点记录' not in '\n'.join(timeline(touch+[pair.replace('11 tick','22 tick')]))
def report_rows(*rows):
    return '\n'.join(timeline(touch+[pair]+['11 tick=66 #critical-30 MARK THP REPORT '+v for v in rows]))
out=report_rows('0 1 0 0','1 1 0 e00002bc','1 0 0 0','1 10 1 0','2 2 0 0','1 1 0 100000000')
assert '提交前尚未见到配对' in out and '失败 0xe00002bc' in out
assert out.count('HID 触摸上报')==2 and 'HID 已接收' not in out
out=report_rows('1 2 1 0','1 0 2 0')
assert '活动 2，抬起 1' in out and 'HID 已接收活动触点和全部抬起报告' in out
assert 'HID 已接收全部抬起报告' in report_rows('1 0 10 0')
assert 'HID 已接收活动触点报告' in report_rows('1 10 0 0')
idle='11 tick=70 #priority-30 EXIT 610 trustd status=0 sig=9 ns=1 code=9'
out='\n'.join(timeline([idle,idle,idle.replace('610','611'),idle.replace('610','612').replace('code=9','code=90'),
                        idle.replace('11 tick','12 tick'),idle.replace('ns=1','ns=2')]))
assert out.count('首次采到 Jetsam 空闲退出')==2
assert '采到 2 个不同 PID，按进程名统计前五项为 trustd 2' in out and '采到 1 个不同 PID' in out
def ws_path(t,values='36 35 34 88 87 18 17',entry=11):
    return f'{entry} tick={t} WS PATH {values}'
out='\n'.join(timeline([ws_path(3),ws_path(4),ws_path(5)]))
assert out.count('连续两次计数相同')==1 and '获锁前 1，获锁后尚未返回 1，围栏未返回 1，送显未返回 1' in out
for mid in ('11 GAP 5 -> 7',ws_path(4,'34 35 34 88 87 18 17'),ws_path(4,'36 35 34 88 89 18 17'),
            ws_path(4,'36 35 34 88 87 18 19'),ws_path(4,'4294967296 35 34 88 87 18 17')):
    assert '连续两次' not in '\n'.join(timeline([ws_path(3),mid,ws_path(5)]))
assert '连续两次' not in '\n'.join(timeline([ws_path(3),ws_path(3),ws_path(4,entry=22)]))
assert '连续两次' not in '\n'.join(timeline([ws_path(t,'34 34 34 87 87 17 17') for t in (3,4)]))
bsd='11 tick=8 WS BSD 99 1 125 478 0 16 3'
out='\n'.join(timeline([bsd,bsd,bsd.replace('11 tick','12 tick'),bsd.replace('125','4294967296')]))
assert out.count('WS 最近 PID 99，PID 变化 1，BSD 返回 125，最近调用号 478，WS 退出 0')==2
assert out.count('全系统看门狗 SIGKILL 累计 0x3e9 16，其他码 3')==2
fb='11 tick=7 TOUCH touch_events=12295 contact_frames=0 active_contacts=0 hid_paired=0 hid_down=0 hid_up=0 hid_errors=0'
assert not list(timeline([fb,fb+' goodix_stage=255']))
out='\n'.join(timeline([fb+f' goodix_stage={s}' for s in (1,3,4,4,5,133)]+
                        [fb.replace('11 tick','12 tick')+' goodix_stage=0']))
assert 'FB Goodix 未编入驱动' in out and out.count('FB Goodix 等待桌面提交')==1
assert 'FB Goodix 开始初始化 HID，工作线程未能启动或已退出' in out
def marker(text):
    return '11 tick=78 #priority-12 MARK '+text
root='ROOT begin_ms=8 published_ms=28 volumes_ms=98 gpu_ms=120'
ram='RAM4K n=513 trim=43 zero=65 upl=900/700 vm=2'
zone='Z4K z=459 n=900 size=4064 upl=940/900 site.struct upl.struct upl_page_info'
out='\n'.join(timeline([marker(s) for s in (
    root,root.replace('=98','=27'),root.replace('=120','=4294967295'),
    ram,ram.replace('513','4294967296'),zone,zone.replace('=940','=4294967296'),
    'IOWAIT match IOMedia ms=7558 rc=0','IOWAIT match IOMedia ms=10 rc=1',
    'WRITER timeout n=24 target=b/2 done=a/2','THP PRELOAD FAIL','THP WORKER FAIL',
    'THP HID BEGIN','THP CALIBRATED')]))
assert out.count('介质发布前')==1 and '8 ms，发布调用 20 ms，卷轮询阶段 70 ms，之后至 GPU 探测前 22 ms，累计 120 ms' in out
assert out.count('内部 UPL')==2 and '900/700，VM 模式 2' in out and '940/900' in out
assert out.count('IOMedia')==1 and '7558 ms' in out and '延后换帧' in out
assert all(s in out for s in ('THP PRELOAD FAIL','THP WORKER FAIL','THP HID BEGIN','THP CALIBRATED'))
import re
board=(Path(__file__).resolve().parents[1]/'package/HesTouchBoard.cpp').read_text()
for tag in re.findall(r'"MARK (THP [^"]+)"',board):
    tag=tag.replace('%u','2').replace('%d','-1').replace('%x','bc').replace('%s','GPI')
    assert tag in '\n'.join(timeline([marker(tag)])), tag
for kind in ('DOMAIN','ROUTE','FIFO','SE2','GPI','FAULT','SE_DMA','DMA_FAIL','MATRIX','IDENT','HEADER','REJECT','BLOCKS','PAIRS','MUTUAL','SELF'):
    tag='THP BUS '+kind+' 1 2 0 ffffffff'
    assert tag in '\n'.join(timeline([marker(tag)]))
assert '启动静置校准完成，256 帧' in '\n'.join(timeline([marker('THP BUS QUIET 100 80 0 80')]))
assert '启动静置校准完成' not in '\n'.join(timeline([marker('THP BUS QUIET ff 80 0 80')]))
assert '已注册中断处理程序' in '\n'.join(timeline([marker('THP IRQ')]))
assert '中断回调' not in '\n'.join(timeline([marker('THP IRQ'),marker('THP EDGE LATCH')]))
for status,reason in enumerate(('帧头全零','帧头全 FF','本帧长度异常','下帧长度异常','字节和不符',
                                 '接收长度不足','正文校验失败','数据块越界','矩阵过短','触点输出参数'),1):
    for source,path in ((1,'中断回调'),(2,'GPIO 锁存'),(3,'中断回调和 GPIO 锁存'),(4,'低电平'),(8,'短读探测')):
        decoded='\n'.join(timeline([marker(f'THP BUS REJECT {status:x} 1058c 1194 {source}')]))
        assert reason in decoded and path+'触发整帧读取' in decoded and '请求 4500 字节' in decoded,decoded
for suffix in ('0 1058c 1194 1','1 10474 2001 4','5 10474 1000 9','b 1058c 1194 2'):
    assert '触发整帧读取' not in '\n'.join(timeline([marker('THP BUS REJECT '+suffix)]))
print('Root clock, independent media wait, touch gates, SPI transport, GPU deferral and memory counters OK')

pmic=['PMIC START FAIL','PMIC n=1 rc=0 retry=0 peak_ms=0',
      'PMIC n=1 rc=4361 retry=0 peak_ms=10000','PMIC n=2 rc=0 retry=1 peak_ms=10250',
      'PMIC n=2 rc=4361 retry=2 peak_ms=10500','PMIC n=2 rc=265 retry=0 peak_ms=10000',
      'PMIC n=2 rc=0 retry=3 peak_ms=123','PMIC n=4294967296 rc=0 retry=0 peak_ms=0']
report='\n'.join(timeline([f'2 tick={i} #critical-{i} MARK {s}' for i,s in enumerate(pmic,1)]))
assert report.count('PMIC 看门狗')==6 and 'PMIC 看门狗线程启动失败' in report
assert '读取被丢弃，等待重试' in report and '重试成功' in report and '10250 ms' in report
assert report.count('停止喂狗')==2 and '0x109' in report
print('PMIC timer start, status, retry, stop and invalid samples OK')

def ctl(write,before,after,seen,polls=1000):
    return (f'7 tick=11 MCQ LANES device_depth=64 its_cpu=4 its_write={write} its_before={before} '
            f'its_after={after} its_seen={seen} its_polls={polls}')
traces=[ctl(0,1,1,1,0),ctl(0,8,8,8),ctl(1,0,9,9),ctl(1,0,0,1),ctl(1,0,0,0)]
report='\n'.join(timeline([t for row in traces for t in (row,row)]+[ctl(1,0,0,0,1001)]))
assert report.count('ITS 目标 CPU4')==5
for why in ('写入前已启用','写入前等待超时','写入后仍有挂起操作','启用位曾置位','写入后未观察到启用位'):
    assert why in report
print('ITS ownership, RWP timeouts and enable readback OK')

def recorded(usb,msg):
    return f'{usb} tick=99 #critical-37 MARK {msg}'

tex='\n'.join(timeline(recorded(1,msg) for msg in
    ('TEX 1 5139','TEX 1 473c','TEX 2 526b','TEX 4 5273','TEX 8 473c','TEX 2 5301')))
assert 'WindowServer 直接导入 1440×2304 IOSurface BGRA，纹理 BGRA8' in tex
assert 'WindowServer IOSurface 纹理创建失败，iosurface_alloc_err，BGRA8，1440×2304' in tex
assert 'SystemUIServer 通过中间缓冲导入 1440×2304 IOSurface RGhA，纹理 RGBA16F' in tex
assert 'Dock 通过中间缓冲' not in tex and tex.count('创建失败')==1
view='1 tick=100 #priority-11 GPU VIEW verified=1 stage=5 view=1 protect=0 same=7 fail=0'
assert '/System/Library/Extensions' in '\n'.join(timeline([view]))
assert '/Library/GPUBundles' in '\n'.join(timeline([view.replace('view=1','view=0')]))
for bad in ('verified=0','stage=4','view=4098','protect=1','same=0','fail=1'):
    field=bad.split('=')[0]
    old=next(v for v in view.split() if v.startswith(field+'='))
    assert '插件目录未确认' in '\n'.join(timeline([view.replace(old,bad)]))

old=['THP PARENT HID','THP BUS SE2 1 20202864 0 927c00','THP BUS DOMAIN 0 0 0 0',
     'THP SPI FAIL','THP PAIRED']
current=['THP PARENT FALLBACK','THP BUS ROUTE 74 9 5 0','THP BUS SE_DMA 927c00 0 1 0',
         'THP BUS IDENT 2 3 10474 1000','THP BUS HEADER 5 10474 1 0',
         'THP BUS MATRIX b 2 1194 7','THP FRAME','THP BASELINE','THP CONTACT',
         'TRIO 129 s=010 grid=1440/1436/1440 mid=1024/768/1024 diff=0/0/0',
         'TRIO 130 s=232 grid=0/0/0 mid=0/0/0 diff=0/1/0']
output='\n'.join(timeline([recorded(12,x) for x in old]+[recorded(13,x) for x in current]))
a,b=output.split('USB 13，')
assert 'PARENT HID' in a and '9600000 Hz' in a and '旧版未记录失败步骤' in a
assert '已观察到 HID 配对，未采到有效帧或接触点' in a and '中央源帧' not in a
assert '仅 QUP 槽 9' in b and 'PARENT FALLBACK' in b and 'SE DMA 已配置' in b
assert '矩阵类型 11，共 2 块，下一帧 4500 字节' in b
assert '版本读取 3 次，第二布局，帧地址 0x10474，初始 4096 字节' in b
assert '帧头字节和不符，地址 0x10474' in b
assert '未采到 HID 配对，已采到接触点' in b and '中央源帧明暗交替' in b
assert b.count('相邻帧采样无效')==1
for step,expected in [(3,'CB4'),(0x13,'页固定'),(0x20,'固件'),(0x23,'QUP')]:
    assert expected in '\n'.join(timeline([recorded(1,f'THP BUS DOMAIN {step:x} 0 1 e0')]))
assert not list(timeline([recorded(1,'THP BUS DOMAIN 100000000 0 1 e0')]))
print('Goodix transport, matrix and contact evidence, adjacent-frame and USB isolation OK')
for fields,label in [('0 0 0 0','版本未识别'),('5 0 0 2','寄存器不匹配'),
        ('6 a5 0 1','传输失败'),('7 90 80 2','未收到匹配应答'),
        ('8 90 80 1','原始帧上报命令已应答'),('9 90 80 2','扫描模式未确认')]:
    result='\n'.join(timeline([recorded(44,'THP BUS AFE '+fields)]))
    assert label in result and '已采到接触点' not in result
flow='FLOW 96 3 7 0/d a/d 0 1500'
tap='TAP 96 3 a/d d 20af 0 6/0/0'
assert '第 96 帧 Surface 3' in '\n'.join(timeline([recorded(1,flow),recorded(1,tap)]))
assert '第 96 帧 Surface 3' not in '\n'.join(timeline([recorded(1,flow),recorded(2,tap)]))
draw=[flow,tap,'RT 96 3 1/d 4 40 2/0/0 fff 62 2d00 0/8ff059f','MIX 96 3 1/d 780/780 1 4 8ff059f/8ff059f']
assert '混合 RB/SP 780/780' in '\n'.join(timeline([recorded(1,s) for s in draw]))
assert '混合 RB/SP' not in '\n'.join(timeline([recorded(1+i//2,s) for i,s in enumerate(draw)]))
print('AFE start status and correlated source frames OK')

long_trace=no_sites.replace('171840','292464').replace('176675','295296').replace('count=1','count=2')
for output in (timeline([no_sites,long_trace]),irq_report(None,[no_sites,long_trace])):
    rows='\n'.join(output)
    assert '12.186' in rows and '7.160' in rows and '12.304' in rows
for n,band in ((360000,'15–25'),(600000,'25–35'),(839999,'25–35')):
    row=long_trace.replace('292464',str(n)).replace('295296',str(n+1))
    for result in (timeline([row]),irq_report(None,[row])):assert band in '\n'.join(result)
assert not list(timeline([long_trace.replace('292464','840000').replace('295296','840001')]))

detail=run_path(str(Path(__file__).with_name('login-display-report.py')))['boot_marker']
for msg,expected in (
    ('GUI exec ms=75616 pid=592 WallpaperControlExtension','WallpaperControlExtension'),
    ('GUI exec ms=205433 pid=810 System Settings','完成 exec'),
    ('GUI gpu ms=80182 pid=592 n=1','尚未确认显示'),
    ('GUI wall_exit ms=81500 pid=592 sig=9 ns=20 code=3e9','code=0x3e9'),
    ('WSFAULT pid=105 code=2 sig=10','EXC_BAD_ACCESS'),
    ('WSFAULT pid=111 code=a sig=10 vm=23/37/0','文件读页失败'),
    ('WSPAGE pid=111 err=5 fs=24 ro=1 root=1 n=1','读页失败，errno=5'),
    ('UPLMEM n=4 site=1 type=3 pages=16384 free=123','页列表头分配失败'),
    ('VM4K ms=237000 free=12000 goal=16384 avail=202201 wire=600000 comp=320200','压缩器 320200'),
    ('VPS 1 free=16381 a=4 i=8 ext=128/128','回收饥饿请求'),
    ('DRAG ext=10 back=7 end=2 palm=0 split=1','接回 7'),
    ('PDP fc=7 writes=1 sets=4 want=3000000/3250000 get=2995200/1747200','回读不符')):
    assert expected in detail(msg),msg
    assert expected in '\n'.join(timeline(['3 tick=2 #critical-8 MARK '+msg])),msg
    assert detail(msg+';') is None
for invalid in ('GUI exec ms=1 pid=8 Wallpaper/secret','GUI gpu ms=0 pid=0 n=1',
                'GUI gpu ms=0 pid=12 n=2','UPLMEM n=1 site=5 type=3 pages=16384 free=12',
                'PDP fc=7 writes=5 sets=4 want=3000000/3250000 get=2995200/1747200'):
    assert detail(invalid) is None
abort='4 PANIC Kernel data abort. at pc 0xfffffff00bbe9ba8, lr 0xbcd059b00bbe9ba8 (saved state: unknown)'
assert '零页偏移 0xe8' in '\n'.join(timeline([abort+' | HES FAULT esr=96000046 low=e8']))
assert '零页偏移' not in '\n'.join(timeline([abort+' | HES FAULT esr=96000046 low=ffffffff']))
assert '内核数据访问异常' in '\n'.join(timeline([abort]))
print('Desktop time, GPU owner, pressure, bounded fault, drag, DVFS diagnostics OK')

for tag,expected in [('BLOCKS 100400 2 9ac 9e','[10,20]'),('PAIRS 12c 12b 1 0','配对 299'),
                     ('MUTUAL 100 200 30 10','最大下降 48'),('SELF 8000 9000 0 12','最大上升 18')]:
    assert expected in '\n'.join(timeline([marker('THP BUS '+tag)]))

tap='TAP flip=87 submit_us=15450 latch_us=8320'
assert '提交前 15.45 ms，确认换帧 8.32 ms' in detail(tap)
assert not detail(tap+' extra') and not detail(tap.replace('87','0'))
launch='LAUNCH input=120050 ms=120140 ops=203 busy=2 warm=0'
assert '输入后 90 ms 内累计 203 条存储命令' in '\n'.join(timeline([marker(launch)]))
for bad in (launch.replace('120140','120049'),launch.replace('120140','120551'),
            launch.replace('203','95'),launch+' extra'):
    assert 'CPU 加速请求' not in '\n'.join(timeline([marker(bad)]))
assert '暂存入队 95' in detail('STAGE tries=128 accepted=95 pages=700')
assert not detail('STAGE tries=128 accepted=95 pages=700 extra')
assert '登录期优先直接读取' in detail('LOGINIO ms=24500 mode=1 bypass=0')
assert 'Dock 已启动' in detail('LOGINIO ms=47000 mode=2 bypass=7101')
assert '超时' in detail('LOGINIO ms=59500 mode=3 bypass=7101')
assert not detail('LOGINIO ms=47000 mode=4 bypass=7101')

assert '延迟逻辑写入累计 128 MiB' in detail('WRITE ms=100 pid=201 ext=0 kind=d mib=128 Test App')
assert '即时逻辑写入累计 64 MiB' in detail('WRITE ms=200 pid=1 ext=1 kind=i mib=64 launchd')
assert not detail('WRITE ms=100 pid=1 ext=1 kind=i mib=63 test')
assert not detail('WRITE ms=100 pid=1 ext=1 kind=x mib=64 test')
assert '进程启动后 244 ms' in detail('EXECBOOST input=253111 exec=256347 ms=256591 warm=0')
assert not detail('EXECBOOST input=253111 exec=256347 ms=256000 warm=0')
assert not detail('EXECBOOST input=253111 exec=256347 ms=257000 warm=0')
assert not detail('EXECBOOST input=250000 exec=256347 ms=256591 warm=0')
