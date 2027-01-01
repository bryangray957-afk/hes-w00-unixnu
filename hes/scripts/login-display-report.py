"""Summarize USB observations without joining separate enumerations or dumping pixels."""
import ast
from collections import Counter
import re
import sys
from pathlib import Path
from runpy import run_path

frames=run_path(str(Path(__file__).with_name('frame-report.py')))
texture_event=run_path(str(Path(__file__).with_name('hes_texture_events.py')))['decode']
irq_sites=run_path(str(Path(__file__).with_name('hes_irq_site.py')))
preemption=irq_sites['preemption']
stage_name=run_path(str(Path(__file__).with_name('hes_touch_stage.py')))['stage_name']
line_re=re.compile(r'(\d+) tick=(\d+) (.*)')
process=re.compile(r'#(?:priority-|critical-)?\d+ (EXEC|EXIT|REASON) (\d+) (WindowServer|loginwindow|Finder|Dock|usermanagerd)(?: (.*))?')
idle_exit=re.compile(r'#(?:priority-|critical-)?\d+ EXIT ([1-9]\d{0,9}) ([A-Za-z0-9_.-]{1,32}) status=0 sig=9 ns=1 code=9')
desktop=re.compile(r"DESKTOP .*?'store_check': (\d+), 'persist_state': (\d+), 'write_pages': (\d+), 'syncs': (\d+), 'io_errors': (\d+), 'gpu_submissions': (\d+), .*")
persona=re.compile(r'PERSONA persona_set=(\d{1,3}) persona_read=(\d{1,3}) reads=(\d{1,10}) execs=(\d{1,10}) abort6=(\d{1,10}) nil_assert=(\d{1,10}) dropped=(\d{1,10})')
modes={0:'未观测',256:'未知值 0',257:'未知值 1',258:'非临时',259:'临时'}
names=('WindowServer','loginwindow','Finder','Dock','Setup Assistant')
marker=re.compile(r'#(?:priority-|critical-)?\d+ MARK (.+)')
gpu_view=re.compile(r'#(?:priority-|critical-)?\d+ GPU VIEW verified=([01]) stage=(\d{1,3}) view=(-?\d{1,10}) protect=(-?\d{1,10}) same=(\d{1,5}) fail=(\d{1,5})')
touch_bus=re.compile(r'THP BUS (DOMAIN|ROUTE|FIFO|SE2|GPI|FAULT|SE_DMA|DMA_FAIL|MATRIX|IDENT|AFE|HEADER|REJECT|QUIET|BLOCKS|PAIRS|MUTUAL|SELF|CAP)((?: [a-f0-9]{1,8}){4})')
touch_report=re.compile(r'THP REPORT ([01]) (10|[0-9]) (10|[0-9]) ([a-f0-9]{1,8})')
frame_status=('有效','全零','全 FF','本帧长度异常','下帧长度异常','字节和不符',
              '接收长度不足','正文校验失败','数据块越界','矩阵过短','触点输出参数或数量异常')
touch_sources={1:'中断回调',2:'GPIO 锁存',3:'中断回调和 GPIO 锁存',4:'低电平',8:'短读探测'}
domain_steps={
    0:'旧版未记录失败步骤，无法区分通道和地址域',
    1:'路由快照、页表发布或寄存器绑定',
    2:'原始流匹配或路由已改变，或全局故障未清',
    3:'CB4 未确认空闲或寄存器初始值不符',
    4:'CB4 所有权或属性回读',
    5:'页表寄存器回读或翻译缓存同步',
    6:'CB4 启用、回读或故障检查',
    7:'流匹配发布或启用后回读',
    8:'启用后触控或存储地址域状态已改变',
    0x10:'GPI 寄存器映射',
    0x11:'通道状态冲突或 SE2 正在使用',
    0x12:'DMA 缓冲分配',
    0x13:'DMA 页固定',
    0x14:'物理页跨度不足',
    0x15:'DMA 页表构造',
    0x16:'分配后通道或 SE2 忙',
    0x20:'SMMU 未就绪或固件未确认释放 CB4',
    0x21:'CB4 寄存器映射',
    0x22:'已有接管尝试或 UFS 域不稳定',
    0x23:'找不到可安全使用的 QUP 路由',
}

def transport(msg, match):
    kind = match[1]
    a,b,c,d = (int(s,16) for s in match[2].split())
    info = None
    if kind=='CAP' and c+d<=a:
        info=f'双通道配对 {a}，缺失 {b}，局部自电容变化 {c}，大范围变化 {d}'
    elif kind=='BLOCKS' and b<=255 and max(c,d)<=8192:
        kinds=','.join(str(i) for i in range(32) if a&(1<<i))
        info=f'共 {b} 块，低 32 种类型中观测到 [{kinds}]，互电容 {c} 字节，自电容 {d} 字节'
    elif kind=='PAIRS' and b+c==a:
        info=f'累计 {a} 帧，配对 {b}，未配对 {c}，自电容短块 {d}'
    elif kind in ('MUTUAL','SELF') and a<=b and max(a,b,c,d)<=65535:
        label='互电容' if kind=='MUTUAL' else '自电容'
        info=f'{label}范围 {a}–{b}，相对起始均值最大下降 {c}，最大上升 {d}'
    elif kind=='DOMAIN':
        info=domain_steps.get(a)
    elif kind=='SE2' and a&1:
        info=f'FIFO 禁用，目标时钟 {d} Hz'
    elif kind=='ROUTE' and 4<=b<116 and a!=b:
        if a==116:
            info=f'仅 QUP 槽 {b}，未接管 GPI'
        elif 4<=a<116 and c<5:
            info=f'GPI 槽 {a}，QUP 槽 {b}，候选通道组 {c}'
    elif kind=='GPI' and c<5:
        info={0:'启动前置条件未满足', 1:'事件环分配', 2:'发送通道分配', 3:'接收通道分配',
              4:'发送通道启动', 5:'接收通道启动', 6:'通道启动命令完成，待验证传输'}.get(a)
    elif kind=='SE_DMA':
        info=f'SE DMA 已配置，时钟 {a} Hz'
    elif kind=='IDENT' and 1<=b<=5 and c in (0x1058c,0x10474) and a<=5:
        state=('传输失败','标准布局','第二布局','全零','全 FF','校验不符')[a]
        info=f'版本读取 {b} 次，{state}，帧地址 0x{c:x}，初始 {d} 字节'
    elif kind=='AFE' and d<=2 and c<=255:
        if a<=5 and not b and not c:
            info=('版本未识别','描述符读取失败','描述符长度无效','描述符校验失败',
                  '描述符结构无效','命令与帧寄存器不匹配')[a]+'，未发送启动命令'
        elif a in (6,7) and b in (0xb5,0xa5,0x90) and d:
            reason='传输失败' if a==6 else '未收到匹配应答'
            info=f'布局 {d}，启动命令 0x{b:x} {reason}，应答 0x{c:x}'
        elif a in (8,9) and b==0x90 and c==0x80 and d:
            info=f'布局 {d}，原始帧上报命令已应答'+('，扫描模式未确认' if a==9 else '')+'，待验证数据帧'
    elif kind=='HEADER' and a<=5 and b in (0x1058c,0x10474):
        info=f'短读帧头{frame_status[a]}，地址 0x{b:x}'
    elif (kind=='REJECT' and 0<a<len(frame_status) and b in (0x1058c,0x10474)
          and 20<=c<=8192 and d in touch_sources):
        reason=('帧头' if a<=5 else '')+frame_status[a]
        info=f'{touch_sources[d]}触发整帧读取，地址 0x{b:x}，请求 {c} 字节，{reason}'
    elif kind=='QUIET' and a==256 and d in (b,c) and 128<=d<=1500 and max(b,c)<=1500:
        info=f'启动静置校准完成，{a} 帧，类型 10/11 阈值 {b}/{c}，当前阈值 {d}'
    elif kind=='MATRIX' and a in (10,11) and 0<b<=255 and 20<=c<=8192:
        info=f'选中矩阵类型 {a}，共 {b} 块，下一帧 {c} 字节，基线计数 {d}'
    elif kind in ('DMA_FAIL','FAULT') and d:
        info=f'传输失败，SMMU 故障状态 0x{d:x}'
    return msg if not info else f'{msg}（{info}）'

def boot_marker(msg):
    if m:=re.fullmatch(r'LOGINIO ms=(\d{1,10}) mode=([123]) bypass=(\d{1,10})',msg):
        ms,mode,count=map(int,m.groups())
        if ms<0xffffffff and count<=0xffffffff:
            why=('登录期优先直接读取','Dock 已启动，恢复暂存','登录期超时，恢复暂存')[mode-1]
            return f'显示时钟 {ms} ms，{why}，跳过暂存 {count} 次'

    if m:=re.fullmatch(r'STAGE tries=(\d{1,10}) accepted=(\d{1,10}) pages=(\d{1,10})',msg):
        tries,accepted,pages=map(int,m.groups())
        if max(tries,accepted,pages)<=0xffffffff:
            return f'中等读取累计尝试 {tries}，暂存入队 {accepted}，入队页数 {pages}'

    if m:=re.fullmatch(r'EXECBOOST input=(\d{1,10}) exec=(\d{1,10}) ms=(\d{1,10}) warm=([01])',msg):
        start,launch,now,warm=map(int,m.groups())
        if start<=launch<=now<=0xffffffff and launch-start<=6001 and now-launch<=601:
            return f'开机 {now} ms，进程启动后 {now-launch} ms 请求补充 CPU 加速，距输入 {now-start} ms，温度限档 {warm}'

    if m:=re.fullmatch(r'TAP flip=(\d{1,10}) submit_us=(\d{1,16}) latch_us=(\d{1,16})',msg):
        frame,submit,latch=map(int,m.groups())
        if 0<frame<=0xffffffff and max(submit,latch)<=0xffffffffffffffff//1000:
            return f'触控上报后第一个新提交帧 {frame}，提交前 {submit/1000:.2f} ms，确认换帧 {latch/1000:.2f} ms'

    if m:=re.fullmatch(r'LAUNCH input=(\d{1,10}) ms=(\d{1,10}) ops=(\d{1,10}) busy=([0-3]) warm=([01])',msg):
        start,now,ops,busy,warm=map(int,m.groups())
        if start<=now<=0xffffffff and now-start<=500 and 96<=ops<=0xffffffff:
            return f'开机 {now} ms，输入后 {now-start} ms 内累计 {ops} 条存储命令，CPU 加速请求，忙簇掩码 {busy}，温度限档 {warm}'

    if m:=re.fullmatch(r'GUI exec ms=(\d{1,10}) pid=([1-9]\d{0,9}) (WindowServer|loginwindow|Finder|Dock|Wallpaper[A-Za-z0-9_. -]{0,23}|VTDecoderXPCService|System Settings|Safari|Notes|Calculator|TextEdit|Preview|App Store|Terminal|Mail|Photos|Maps)',msg):
        if int(m[1])<=0xffffffff and int(m[2])<=0x7fffffff:
            return f'开机 {m[1]} ms，{m[3]} PID {m[2]} 完成 exec'
    if m:=re.fullmatch(r'GUI gpu ms=(\d{1,10}) pid=([1-9]\d{0,9}) n=(1|128|1024)',msg):
        if int(m[1])<=0xffffffff and int(m[2])<=0x7fffffff:
            return f'开机 {m[1]} ms，PID {m[2]} 的 GPU 连接第 {m[3]} 次成功提交，尚未确认显示'
    if m:=re.fullmatch(r'GUI wall_exit ms=(\d{1,10}) pid=([1-9]\d{0,9}) sig=(\d{1,3}) ns=(\d{1,10}) code=([0-9a-f]{1,16})',msg):
        if max(int(m[1]),int(m[4]))<=0xffffffff and int(m[2])<=0x7fffffff and int(m[3])<128:
            return f'开机 {m[1]} ms，壁纸相关进程 PID {m[2]} 退出，信号 {m[3]}，ns={m[4]} code=0x{m[5]}'
    if m:=re.fullmatch(r'WSFAULT pid=([1-9]\d{0,9}) code=([0-9a-f]{1,16}) sig=(10|11)(?: vm=(\d{1,3})/(\d{1,3})/(\d{1,3}))?',msg):
        vm=tuple(int(x) for x in m.groups()[3:] if x is not None)
        if int(m[1])<=0x7fffffff and all(x<=255 for x in vm):
            detail='，同线程近期文件读页失败' if vm[:2]==(23,37) else ''
            return f'WindowServer PID {m[1]} 发生 EXC_BAD_ACCESS，code=0x{m[2]}，信号 {m[3]}{detail}'
    if m:=re.fullmatch(r'WSPAGE pid=([1-9]\d{0,9}) err=(-?\d{1,10}) fs=(\d{1,3}) ro=([01]) root=([01]) n=([1-9]\d{0,9})',msg):
        if int(m[1])<=0x7fffffff and -2**31<=int(m[2])<2**31 and int(m[3])<=255 and int(m[6])<2**32:
            return f'WindowServer PID {m[1]} 读页失败，errno={m[2]}，文件系统标记 {m[3]}，只读 {m[4]}，根卷 {m[5]}，累计 {m[6]} 次'
    if m:=re.fullmatch(r'UPLMEM n=([1-9]\d{0,9}) site=([123]) type=([a-f0-9]{1,8}) pages=(\d{1,10}) free=(\d{1,10})',msg):
        if max(int(m[1]),int(m[4]),int(m[5]))<=0xffffffff:
            kind=('页列表头','位图','优先级表')[int(m[2])-1]
            return f'UPL {kind}分配失败，累计 {m[1]} 次，类型 0x{m[3]}，请求 {m[4]} 页，空闲 {m[5]} 页'
    if m:=re.fullmatch(r'WRITE ms=(\d{1,10}) pid=(\d{1,10}) ext=([01]) kind=([id]) mib=([1-9]\d{0,13}) ([A-Za-z0-9_. -]{1,16})',msg):
        if int(m[1])<=0xffffffff and int(m[2])<=0x7fffffff and 64<=int(m[5])<1<<44:
            kind='即时' if m[4]=='i' else '延迟'
            return f'开机 {m[1]} ms，{m[6]} PID {m[2]}，ext={m[3]}，{kind}逻辑写入累计 {m[5]} MiB'
    if m:=re.fullmatch(r'VM4K ms=(\d{1,10}) free=(\d{1,10}) goal=(\d{1,10}) avail=(\d{1,10}) wire=(\d{1,10}) comp=(\d{1,10})',msg):
        if max(map(int,m.groups()))<=0xffffffff:
            return (f'开机 {m[1]} ms，VM 页数，空闲 {m[2]}，目标 {m[3]}，可用 {m[4]}，'
                    f'固定 {m[5]}，压缩器 {m[6]}')
    if m:=re.fullmatch(r'VPS (\d{1,10}) free=(\d{1,10}) a=(\d{1,10}) i=(\d{1,10}) ext=(\d{1,10})/(\d{1,10})',msg):
        if max(map(int,m.groups()))<=0xffffffff:
            return f'回收饥饿请求 {m[1]}，空闲 {m[2]} 页，活跃 {m[3]}，非活跃 {m[4]}，外部队列 {m[5]}/{m[6]}'
    if m:=re.fullmatch(r'DRAG ext=(\d{1,10}) back=(\d{1,10}) end=(\d{1,10}) palm=(\d{1,10}) split=(\d{1,10})',msg):
        if max(map(int,m.groups()))<=0xffffffff:
            return f'单指拖动延续 {m[1]} 次，接回 {m[2]}，到期 {m[3]}，手掌拦截 {m[4]}，重新确认 {m[5]}'
    if m:=re.fullmatch(r'PDP fc=([0-7]) writes=(\d{1,10}) sets=(\d{1,10}) want=(\d{1,7})/(\d{1,7}) get=(\d{1,7})/(\d{1,7})',msg):
        if int(m[2])<=int(m[3])<=0xffffffff and max(map(int,m.groups()[3:]))<=4500000:
            state=('未启用','消息不支持','无通道描述','描述不匹配','映射失败','已就绪','回读匹配','回读不符，已停用')[int(m[1])]
            return (f'Prime 快速通道{state}，快速写入 {m[2]} 次，总调频 {m[3]} 次，'
                    f'两簇目标上限 {m[4]}/{m[5]} kHz，最近回读 {m[6]}/{m[7]} kHz')
    if msg=='THP IRQ':
        return 'THP IRQ（已注册中断处理程序）'
    if msg=='THP EDGE ISR':
        return 'THP EDGE ISR（中断回调确认了 GPIO 状态）'
    if msg=='THP EDGE LATCH':
        return 'THP EDGE LATCH（轮询读到 GPIO 锁存位）'
    if msg=='THP LEVEL LOW':
        return 'THP LEVEL LOW（轮询读到低电平）'
    if msg=='THP SKIP SINGLE OVERFLOW':
        return 'THP SKIP SINGLE OVERFLOW（单指轨迹跳过一帧点簇溢出，未上报坐标）'
    if msg=='PMIC START FAIL':
        return 'PMIC 看门狗线程启动失败'
    if m:=re.fullmatch(r'PMIC n=(\d{1,10}) rc=(\d{1,5}) retry=([0-2]) peak_ms=(\d{1,10})',msg):
        n,rc,retry,gap=map(int,m.groups())
        if max(n,gap)>0xffffffff or rc>0xffff:
            return
        if rc==0:
            status='成功' if not retry else '重试成功'
        elif rc==0x1109 and retry<2:
            status='读取被丢弃，等待重试'
        else:
            status='停止喂狗'
        return (f'PMIC 看门狗 {status}，累计成功 {n} 次，返回码 0x{rc:x}，'
                f'本轮重试 {retry} 次，距上次成功的最大间隔 {gap} ms')
    if m:=re.fullmatch(r'ROOT begin_ms=(\d{1,10}) published_ms=(\d{1,10}) volumes_ms=(\d{1,10}) gpu_ms=(\d{1,10})',msg):
        start,pub,vol,gpu=map(int,m.groups())
        if start<=pub<=vol<=gpu<0xffffffff:
            return (f'设备计时起点至介质发布前 {start} ms，发布调用 {pub-start} ms，'
                    f'卷轮询阶段 {vol-pub} ms，之后至 GPU 探测前 {gpu-vol} ms，累计 {gpu} ms')
    if m:=re.fullmatch(r'IOWAIT match IOMedia ms=(\d{1,10}) rc=0',msg):
        if int(m[1])<0xffffffff:
            return f'IOMedia 匹配等待 {m[1]} ms，可能与启动阶段重叠'
    if m:=re.fullmatch(r'RAM4K n=(\d{1,10}) trim=(\d{1,10}) zero=(\d{1,10}) upl=(\d{1,10})/(\d{1,10}) vm=(\d{1,10})',msg):
        if max(map(int,m.groups()))<=0xffffffff:
            return (f'临时 Data 驻留 {m[1]} 页，UNMAP 回收 {m[2]} 页，全零写入 {m[3]} 页，'
                    f'内部 UPL 创建/销毁 {m[4]}/{m[5]}，VM 模式 {m[6]}')
    if m:=re.fullmatch(r'Z4K z=(\d{1,10}) n=(\d{1,10}) size=(\d{1,10})(?: upl=(\d{1,10})/(\d{1,10}))?(?: [^=]{1,38})?',msg):
        if max(map(int,m.groups('0')))<=0xffffffff:
            upl=f'，内部 UPL 创建/销毁 {m[4]}/{m[5]}' if m[4] else ''
            return f'内核分配区 {m[1]} 计数 {m[2]}，采样请求 {m[3]} 字节'+upl
    if m:=re.fullmatch(r'WRITER (ready|timeout) n=(\d{1,2}) target=[a-f0-9]{1,8}/[a-f0-9]{1,8} done=[a-f0-9]{1,8}/[a-f0-9]{1,8}',msg):
        return '显示等待 GPU 写入'+('完成' if m[1]=='ready' else '超时，延后换帧')
    if msg in ('THP WAIT','THP DESKTOP WAIT SUBMIT','THP HID BEGIN','THP FAMILY','THP HID',
               'THP AFE PAIRED','THP AFE INPUT ONLY','THP CMR TWO SCANS','THP WORKER FAIL','THP PRELOAD FAIL','THP PAD FAIL','THP MAP','THP CALIBRATED',
               'THP HEADER SAME','THP HEADER NEW','THP HEADER INVALID','THP BAD FRAME',
               'THP CLOCK FAIL','THP CLOCK RESTORED','THP CONFIG FAIL','THP POWER BEGIN',
               'THP SE2','THP SE2 BEGIN','THP RESET','THP RAIL','THP SPI FAIL','THP POLL'):
        return msg
    if msg in ('THP BUS STOP','THP PARENT HID','THP PARENT FALLBACK',
               'THP CHECKSUM RECOVERED','THP FILTER FLOOD','THP QUIET EXPIRED'):
        return msg
    if m:=touch_bus.fullmatch(msg):
        return transport(msg,m)
    if re.fullmatch(r'THP PADS capable=[a-f0-9]{1,8} claimed=[a-f0-9]{1,8}',msg):
        return msg

def timeline(lines):
    sessions={}
    for line in lines:
        line=line.strip()
        gap=re.fullmatch(r'(\d+) GAP (\d+) -> (\d+)',line)
        match=line_re.fullmatch(line)
        amfi=re.fullmatch(r'(\d+) PANIC "?AMFI: failed to create OSDictionary copy: (\d{1,10})\b(.*)',line)
        masked=re.fullmatch(r'(\d+) PANIC "?Interrupts held disabled timed out: (\d{1,10}) us >= (\d{1,10}) us(?: .*)?',line)
        timeout=re.fullmatch(r'(\d+) PANIC "?preemption disable timeout exceeded: '
            r'(?:gross \d{1,10}\.\d{1,3} ms, net )?(\d{1,10})\.(\d{1,3}) ms >= '
            r'(\d{1,10})\.(\d{1,3}) ms(?: .*)?',line,re.I)
        stack=re.fullmatch(r'(\d+) PANIC "?Invalid kernel stack pointer \(probable overflow\)\. at pc 0x[0-9a-fA-F]{16}, lr 0x[0-9a-fA-F]{16} .*',line)
        fault=re.fullmatch(r'(\d+) PANIC "?Kernel data abort\. at pc 0x[0-9a-fA-F]{16}.*',line)
        event=gap or match or amfi or masked or stack or timeout or fault
        if not event:continue
        key=event[1]
        state=sessions.setdefault(key,dict(rows=[],sub=[],seen=set(),last=0,store=None))
        rows=state['rows']
        if fault:
            detail=re.search(r' \| HES FAULT esr=([0-9a-f]{1,8}) low=([0-9a-f]{1,8})$',line)
            summary='内核数据访问异常'
            if detail:
                summary+=f'，ESR 0x{detail[1]}'
                if int(detail[2],16)<4096:
                    summary+=f'，零页偏移 0x{detail[2]}'
            rows.append(summary)
            continue
        if stack:
            rows.append('内核崩溃，线程栈指针落入下保护页，疑似栈溢出')
            continue
        if masked:
            rows.append(f'内核崩溃，普通中断屏蔽 {masked[2]} 微秒，阈值 {masked[3]} 微秒')
            continue
        if timeout:
            # timeout.c prints the microsecond remainder without left padding.
            ms,us,limit,tail=map(int,timeout.groups()[1:])
            rows.append(f'内核崩溃，禁止抢占净时长 {ms}.{us:03} 毫秒，阈值 {limit}.{tail:03} 毫秒')
            continue
        if amfi:
            detail=re.search(r'\bAMFI-COPY proc=([A-Za-z0-9._-]{1,63}) D58 (?:CD [0-9a-fA-F]{12} (PROC|VNODE|BLOB)\b|NO ACTIVE COPY\b)',amfi[3])
            suffix=f'，进程 {detail[1]}，路径 '+(detail[2] or '未捕获') if detail else ''
            rows.append(f'内核崩溃，AMFI 复制权限字典失败，返回 {amfi[2]}'+suffix)
            continue
        if gap:
            state.pop('path',None)
            state.pop('goodix',None)
            rows.append(f'采集序号跳变 {gap[2]} → {gap[3]}')
            continue
        _,tick,body=match.groups()
        tick=int(tick)
        state['last']=tick
        prefix=f'{tick}  '
        if m:=re.fullmatch(r'TOUCH (?:\w+=\d+ )+goodix_stage=(\d{1,3})',body):
            stage=stage_name(int(m[1]),chinese=True)
            if stage and state.get('goodix')!=stage:
                state['goodix']=stage
                rows.append(prefix+'FB Goodix '+stage)
            continue
        if m:=re.fullmatch(r'WS BSD((?: \d{1,10}){7})',body):
            values=tuple(map(int,m[1].split()))
            if max(values)>0xffffffff or state.get('bsd')==values:
                continue
            state['bsd']=values
            pid,changes,calls,last,exits,wd,other=values
            rows.append(prefix+f'WS 最近 PID {pid}，PID 变化 {changes}，BSD 返回 {calls}，最近调用号 {last}，'
                        f'WS 退出 {exits}，全系统看门狗 SIGKILL 累计 0x3e9 {wd}，其他码 {other}')
            continue
        if m:=re.fullmatch(r'WS PATH((?: \d{1,10}){7})',body):
            values=tuple(map(int,m[1].split()))
            enter,locked,leave,wait,wait_done,send,send_done=values
            # Independent relaxed loads may straddle a concurrent return.
            # Only describe a backlog if an identical complete sample repeats.
            if max(values)>0xffffffff or not (enter>=locked>=leave and wait>=wait_done and send>=send_done):
                state.pop('path',None)
                continue
            old=state.get('path')
            same=old and old[0]==values and tick>old[1]
            repeats=old[2]+1 if same else 1
            state['path']=values,tick,repeats
            if not same:
                rows.append(prefix+f'WS 提交进入、获锁、返回 {enter}/{locked}/{leave}，围栏等待 {wait}/{wait_done}，送显调用 {send}/{send_done}')
            elif repeats==2 and (enter!=leave or wait!=wait_done or send!=send_done):
                rows.append(prefix+f'连续两次计数相同，获锁前 {enter-locked}，获锁后尚未返回 {locked-leave}，围栏未返回 {wait-wait_done}，送显未返回 {send-send_done}')
            continue
        if m:=gpu_view.fullmatch(body):
            verified,stage,view,protect,same,fail=map(int,m.groups())
            if not verified or stage!=5 or protect or not same or fail or view not in (0,1):
                rows.append(prefix+f'Metal 插件目录未确认，阶段 {stage}，视图 {view}，保护错误 {protect}，失败 {fail}')
            else:
                path='/System/Library/Extensions' if view else '/Library/GPUBundles'
                rows.append(prefix+f'Metal 插件目录就绪 {path}，已核对 {same} 个文件')
            continue
        if record:=preemption(body):
            count,net,gross,pcs=record
            band=irq_sites['band_name'](net)
            key=('preempt',band)
            old=state.get(key)
            if old and (count<=old[0] or old[1:]!=record[1:]):continue
            state[key]=record
            where=f'，恢复点 0x{pcs[-1]:08x}' if pcs[-1] else ''
            rows.append(prefix+f'禁止抢占超限 {count} 次，{band}首次净时长 {net/24000:.3f} 毫秒，总时长 {gross/24000:.3f} 毫秒'+where)
            continue
        if body.startswith('MCQ LANES ') and (m:=re.search(
                r' its_cpu=([45]) its_write=([01]) its_before=([0189]) its_after=([0189]) its_seen=([0189]) its_polls=(\d{1,4})$',body)):
            cpu,write,before,after,seen,polls=map(int,m.groups())
            if polls>1000 or m.groups()==state.get('its'):continue
            state['its']=m.groups()
            if not write:
                why='写入前已启用' if (before|after)&1 else '写入前等待超时'
            elif after&8:
                why='写入后仍有挂起操作'
            elif seen&1:
                why='启用位曾置位，最终未保持'
            else:
                why='写入后未观察到启用位'
            rows.append(prefix+f'ITS 目标 CPU{cpu}，{why}，CTLR 位 0/3 由 {before} 变为 {after}，轮询 {polls} 次')
            continue
        if m:=re.fullmatch(r'IRQ DMA irq_slow=(\d+) irq_peak_ticks=(\d+) irq_site=(\d+) md_setup_ms=(\d+) s1_wait_ms=(\d+) s1_install_ms=(\d+) s1_revoke_ms=(\d+)',body):
            count,peak,site,*costs=map(int,m.groups())
            if max(count,peak,site,*costs)>0xffffffff:continue
            if count and (count,peak,site)!=state.get('irq'):
                state['irq']=count,peak,site
                where=f'，恢复点 0x{site:08x}' if site else ''
                rows.append(prefix+f'普通中断屏蔽超限 {count} 次，峰值 {peak/24:.1f} 微秒'+where)
            if max(costs)<0xffffffff:state['dma']=costs
            continue
        if m:=marker.fullmatch(body):
            if r:=touch_report.fullmatch(m[1]):
                paired,down,up=map(int,r.groups()[:3])
                if not 1<=down+up<=10:continue
                status=int(r[4],16)
                phase='已见配对' if paired else '尚未见到配对'
                result=f'失败 0x{status:08x}' if status else '成功'
                rows.append(prefix+f'HID 触摸上报{result}，提交前{phase}，活动 {down}，抬起 {up}')
                if paired and not status:
                    state['hid_ok']=state.get('hid_ok',0)|(1 if down else 2)
                continue
            if m[1].startswith('TEX '):
                if summary:=texture_event(m[1]):
                    rows.append(prefix+summary)
                continue
            if m[1] in ('THP PAIRED','THP FRAME','THP CONTACT','THP BASELINE',
                        'THP SPI FAIL','THP SE2','THP HID BEGIN','THP CALIBRATED'):
                # CONTACT and PAIRED are independent one-shot markers. Their
                # receipt order does not tell us if HID accepted any report.
                touch=state.setdefault('touch',{})
                touch.setdefault(m[1],len(touch))
            if summary:=boot_marker(m[1]):
                rows.append(prefix+summary)
                continue
        if (m:=re.fullmatch(r'DOCK dock_pid=(\d{1,10}) pid_changes=(\d{1,10}) calls=(\d{1,10}) last_call=(\d{1,10}) opens=(\d{1,10}) errors=(\d{1,10}) last_error=(\d{1,10})',body)):
            vals=tuple(map(int,m.groups()))
            if max(vals)>0xffffffff or not vals[0]:continue
            pid,changes,calls,last,opens,errors,err=vals
            state['seen'].add('Dock')
            if vals!=state.get('dock'):
                rows.append(prefix+f'Dock PID {pid}，PID 观测变化 {changes}，系统调用 {calls}，最近调用 {last}，成功打开 {opens}，筛选后错误 {errors}，最近错误调用 {err>>16} errno {err&65535}')
                state['dock']=vals
            continue
        if (m:=persona.fullmatch(body)):
            written,read,count,started,abort,nil,drops=map(int,m.groups())
            if written not in modes or read not in modes or max(count,started,abort,nil,drops)>0xffffffff:continue
            state['drops']=max(state.get('drops',0),drops)
            current=(written,read,count,started,abort,nil)
            if state.get('persona')!=current:
                rows.append(prefix+f'缓存写入 {modes[written]}，usermanagerd 读取 {modes[read]}，累计读取 {count}，启动 {started}，信号 6 退出 {abort}，空值断言 {nil}')
                state['persona']=current
            continue
        if body.startswith(("MOUNT {","{'seq':")) and len(body)<2048:
            try: data=ast.literal_eval(body[6:] if body.startswith("MOUNT ") else body)
            except (SyntaxError,TypeError,ValueError,RecursionError):continue
            if not isinstance(data,dict):continue
            if data.get('blank_fill') is True and not state.get('blank'):
                rows.append(prefix+'首次观测到清屏标志，曾收到全部图层关闭请求')
                state['blank']=True
            drops=data.get('dropped')
            if type(drops) is int and 0<=drops<=0xffffffff:
                state['drops']=max(state.get('drops',0),drops)
            if all(isinstance(data.get(k),list) for k in ('exec_seen','exit_seen')):
                started,exited=([n for n in names if n in data[k]] for k in ('exec_seen','exit_seen'))
                state['seen'].update(started)
                if state.get('flags')!=(started,exited):
                    rows.append(prefix+'累计启动标志 '+('、'.join(started) or '无')+'，退出标志 '+('、'.join(exited) or '无'))
                    state['flags']=(started,exited)
            continue
        if m:=re.fullmatch(r'#(?:priority-|critical-)?\d+ MARK (WS (?:FIRST METHOD|SUBMIT BEGIN|submit rc=[0-9a-f]+)|DEXT COPY (?:BEGIN|OK|NULL)|THP (?:DEXT (?:BEGIN|SERVER|FAIL)|FAIL phase=\d+ spi=-?\d+|PAIRED|FRAME|CONTACT|RESIZED|BASELINE)|DPU STABLE [0-9a-f ]+)',body):
            rows.append(prefix+m[1])
            continue
        if m:=re.fullmatch(r'BOOT CLOCK ws_ok_ms=(\d{1,10}) ws_error_ms=(?:NA|\d+) surface_ms=(\d{1,10}) .*',body):
            submit,surface=map(int,m.groups())
            if 0<submit<=surface<0xffffffff and not state.get('first_surface'):
                rows.append(prefix+f'设备端 WS 首次成功提交至首帧传输 {surface-submit} ms')
                state['first_surface']=True
            continue
        if m:=idle_exit.fullmatch(body):
            # OS_REASON_JETSAM / JETSAM_REASON_MEMORY_IDLE_EXIT in the
            # pinned XNU headers. This code alone does not establish OOM.
            idle=state.setdefault('idle',{})
            if not idle:rows.append(prefix+'首次采到 Jetsam 空闲退出')
            idle.setdefault(m[1],m[2])
        proc=process.fullmatch(body)
        if proc:
            kind,pid,name,detail=proc.groups()
            if kind=='EXEC':
                state['seen'].add(name)
                rows.append(prefix+f'{name} 启动 PID {pid}')
            elif kind=='REASON' and '_gPersonaManager != nil' in (detail or ''):
                rows.append(prefix+f'{name} PID {pid} Persona 管理器空值断言')
            elif kind=='EXIT' and (sig:=re.search(r'\bsig=(\d+)\b',detail or '')):
                rows.append(prefix+f'{name} PID {pid} 退出，信号 {sig[1]}')
            continue
        if (snap:=desktop.fullmatch(body)):
            status,mode,writes,syncs,errors,submitted=map(int,snap.groups())
            if status>65535 or mode>65535 or max(writes,syncs,errors,submitted)>0xffffffff:
                rows.append(prefix+'存储快照数值越界')
                continue
            state['sub'].append((tick,submitted))
            current=(status,mode,bool(writes),bool(syncs),errors)
            if state['store']!=current:
                state['store']=current
                check={255:'无探测结果',0:'卷头匹配',1:'签名未识别',2:'卷头校验失败',
                       3:'页数或种子不匹配',4:'读取失败',5:'首块全零，区域占用情况未知',
                       6:'未就绪'}.get(status,'未知状态')
                rows.append(prefix+f'存储检查 {status}（{check}），持久化状态 {mode}，写入页 {writes}，同步 {syncs}，错误 {errors}')
            state['counters']=tuple(max(x,y) for x,y in zip(state.get('counters',(0,0,0)),(writes,syncs,errors)))
            continue
        mark=frames['event'].fullmatch(line)
        if not mark:continue
        msg=mark[2]
        if msg=='initial blank fill':
            rows.append(prefix+'显示驱动完成全图层关闭后的黑色填充，触发原因未知')
            state['blank']=True
        elif (pix:=frames['pixel'].fullmatch(msg)):
            n,raw,alpha,lit,peak,pitch=map(int,pix.groups())
            if n and 0<=lit<=raw<=1440*2304 and alpha<=1440*2304 and peak<=255 and pitch==11520:
                rows.append(prefix+f'转换帧 {n} 非黑 {lit}/3317760')
        elif msg.startswith(frames['source_events']):
            state.setdefault('source',[]).append(msg)
        elif msg.startswith(('DPU ','SCAN ','STORE ','TRIO ')):
            # Keep the existing validated decoder and omit generic footer lines.
            for row in frames['report']([line]):
                if row.startswith(('直扫源帧','DPU ','Data ','垂直同步','面板时间戳','硬件同步','已确认退回','未确认回退','图层归属','FP16 ','相邻帧采样无效')) or (
                    msg.startswith('TRIO ') and row.startswith('第 ') and '，槽 ' in row):
                    rows.append(prefix+row)
    for key,state in sessions.items():
        if not state['rows'] and 'drops' not in state and 'source' not in state:continue
        yield f'USB {key}，按主机接收顺序，末条 tick {state["last"]}'
        if 'dma' in state:
            setup,wait,install,revoke=state['dma']
            yield (f'DMA 跨线程累计毫秒，准备 {setup}，等待 S1 锁 {wait}，'
                   f'映射 {install}，解除 {revoke}，并发时段可重叠')
        yield from state['rows']
        yield from frames['surface_flow'](state.get('source',[]))
        if touch:=state.get('touch'):
            paired='已观察到 HID 配对' if 'THP PAIRED' in touch else '未采到 HID 配对'
            if 'THP CONTACT' in touch:
                progress='已采到接触点'
                if 'THP PAIRED' in touch:
                    progress+=('，首条触点记录早于配对记录' if touch['THP CONTACT']<touch['THP PAIRED']
                               else '，首条触点记录晚于配对记录')
                if not state.get('hid_ok'):progress+='，触点记录无法确认 HID 上报或桌面响应'
            elif 'THP BASELINE' in touch or 'THP FRAME' in touch:
                progress='已采到基线' if 'THP BASELINE' in touch else '已采到有效帧'
                progress+='，未采到接触点'
            else:
                progress='未采到有效帧或接触点'
            yield f'触控汇总，{paired}，{progress}'
        if accepted:=state.get('hid_ok'):
            kinds={1:'活动触点',2:'全部抬起',3:'活动触点和全部抬起'}[accepted]
            yield f'观察到配对后，HID 已接收{kinds}报告，仍需确认桌面响应'
        if idle:=state.get('idle'):
            leaders='、'.join(f'{name} {n}' for name,n in Counter(idle.values()).most_common(5))
            yield f'Jetsam 空闲退出，采到 {len(idle)} 个不同 PID，按进程名统计前五项为 {leaders}。单凭退出码无法确认内存耗尽。'
        if 'drops' in state:yield f'内核诊断队列累计丢弃峰值 {state["drops"]}'
        if 'counters' in state:
            writes,syncs,errors=state['counters']
            yield f'Data 计数峰值 写入页 {writes}，同步 {syncs}，错误 {errors}'
        if state['sub']:
            yield '非 WindowServer GPU 提交计数峰值 '+str(max(v for _,v in state['sub']))
        missing=[name for name in ('Finder','Dock') if name not in state['seen']]
        if missing:yield '未采到 '+'、'.join(missing)+' 的启动事件'
        yield '接收时序可能受队列延迟影响。源帧统计不能证明面板已显示，缺失事件不能证明进程未运行。'
if __name__=='__main__':
    for row in timeline(sys.stdin):print(row)
