"""Correlate boot-time HD224 measurements within a single USB enumeration."""
import re
import sys
from pathlib import Path

LINE = re.compile(r'^(\d+) tick=\d+ #critical-\d+ MARK DPU (HERTZ|DCSSEQ|RATECHECK|RATEBACK|HIGHBACK|AUTOCOUNT|AUTORESULT|RATE|START|TE_FAIL|TIMER|LOST) ([0-9a-f]+) ([0-9a-f]+) ([0-9a-f]+)$')

def runs(lines):
    groups = {}
    for line in lines:
        hit = LINE.fullmatch(line.strip())
        if not hit:
            continue
        device, kind, *args = hit.groups()
        groups.setdefault(device, []).append((kind, *(int(x,16) for x in args)))
    return groups

def assess(events):
    if any(k in ('TE_FAIL','TIMER','LOST') for k,*_ in events):
        return '同步或图层异常，需检查后续日志'
    starts = [i for i,e in enumerate(events) if e[0]=='START']
    if len(starts)!=1 or events[starts[0]][2:]!=(1,1):
        return '缺少唯一有效的显示启动记录'
    if starts[0]!=len(events)-1:
        return '启动后出现额外切频记录，需复核'
    seq = events[:-1]
    if not seq:
        return '缺少面板频率测量'
    if ('RATE',165,0,0) in seq:
        modes=[e for e in seq if not e[0].startswith('AUTO')]
        cfg=[e for e in seq if e[0].startswith('AUTO')]
        initial=seq[0][1]
        expected=[('HERTZ',initial,0,0)]
        if initial!=165:expected.append(('DCSSEQ',13,13,0))
        expected.extend([('RATECHECK',initial,165,165),('RATE',165,0,0)])
        if (initial in (60,120,165) and modes==expected and len(cfg)==4
                and all(k=='AUTOCOUNT' and phase==i and abs(a-count)<=1 and abs(b-count)<=1
                        for i,((k,phase,a,b),count) in enumerate(zip(cfg,(6,12,12))))
                and cfg[3]==('AUTORESULT',2,0x80000001,165) and seq==expected[:-1]+cfg+expected[-1:]):
            return '两轮面板同步均为 165 Hz，两路传输计数通过，桌面目标为 165 Hz'
        return '165 Hz 面板或双路传输证据不完整'
    seq=[e for e in seq if not e[0].startswith('AUTO')]
    if not seq:return '缺少面板频率测量'
    if seq[-3:]==[('DCSSEQ',15,15,0),('RATECHECK',165,120,120),('RATE',120,0,0)]:
        return '165 Hz 未通过，回退后两轮面板同步均为 120 Hz'
    if seq in ([('HERTZ',60,0,0),('DCSSEQ',15,15,0),('RATECHECK',60,120,120),('RATE',120,0,0)],
               [('HERTZ',120,0,0),('RATECHECK',120,120,120),('RATE',120,0,0)]):
        return '启动时两轮面板同步和合成目标均为 120 Hz'
    if seq[-1]==('RATE',60,0,0):
        if (len(seq)==6 and seq[:3]==[('HERTZ',60,0,0),('DCSSEQ',15,15,0),('RATECHECK',60,60,60)]
                and seq[3][:3]==('DCSSEQ',13,0) and seq[4]==('RATEBACK',0,0,15)):
            return f'切频指令完成后两轮实测均为 60 Hz，恢复包完成 0/13（状态 0x{seq[3][3]:x}），未再测量，合成目标 60 Hz'
        if len(seq)>=2 and seq[-2][:3]==('RATEBACK',1,60):
            return '恢复后实测 60 Hz，合成目标 60 Hz'
        if seq==[('HERTZ',60,0,0),('HERTZ',60,1,60),('RATE',60,0,0)]:
            return '旧版合包命令完成，面板复测仍为 60 Hz'
        return '合成目标 60 Hz，切换后的面板频率未确认'
    return '切频证据不完整或不一致'

if __name__=='__main__':
    with Path(sys.argv[1]).open() as stream:
        groups = runs(stream)
    if not groups:
        raise SystemExit('未找到 HD224 显示记录')
    for device,events in groups.items():
        print(device, assess(events))
