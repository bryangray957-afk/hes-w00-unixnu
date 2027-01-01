"""Summarize HES live.txt observations separately for each USB enumeration.

VM4K, WRITE, GUI, LAUNCH and EXECBOOST have comparable device uptime. RAM4K and
VPS are sparse critical-queue samples. Exit messages can arrive much later.
"""
from __future__ import annotations

from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path
import re
import sys
from hes_app_health import describe
from hes_dpu_counts import DPU_COUNTS

SERVICES=('Safari','com.apple.WebKit.WebContent','com.apple.WebKit.Networking',
          'com.apple.WebKit.GPU','bluetoothd','BlueTool','airportd','locationd',
          'timed','com.apple.WebKit','WiFiAgent','SafariLaunchAgent',
          'SafariBookmarksSyncAgent','SafariNotificationAgent',
          'System Settings','Network','ControlCenter','configd','clocksyncd',
          'lsd','runningboardd','xpcproxy','launchservicesd','syspolicyd',
          'Notes','Calculator','Preview','TextEdit','iconservicesd',
          'NotificationCenter','WidgetKit','WidgetExtension','chronod','widgetd',
          'WeatherWidget','iconservicesagent','IconServicesAgent','Dock',
          'Spotlight','corespotlightd','pkd','unixnu-absentd')
APPS=('none','System Settings','Safari','Notes','Calculator','Preview','TextEdit')
CALLERS=('none','launchd spawn','other spawn','execve','resource')
START=re.compile('START '+ ' '.join(k+r'=(\d{1,10})' for k in (
    'spawn_returns','spawn_failures','exec_failures','fail_ms','fail_kind',
    'fail_errno','app_id','app_ms','procs','proc_limit')))
DPU=re.compile('DPU COUNTS '+' '.join(k+r'=(\d{1,10})' for k in DPU_COUNTS))


@dataclass
class Session:
    health: dict = field(default_factory=dict)
    banks: set = field(default_factory=set)
    first_start: tuple | None = None
    probes: dict = field(default_factory=dict)
    ws_samples: list = field(default_factory=list)
    display_samples: list = field(default_factory=list)
    latest_start: tuple | None = None
    start_errors: set = field(default_factory=set)
    resource_errors: set = field(default_factory=set)
    last_vm: int | None = None
    max_data: int | None = None
    map_sizes: set = field(default_factory=set)
    no_space: dict = field(default_factory=dict)
    max_vps: int = 0
    writers: dict = field(default_factory=dict)
    killed: set = field(default_factory=set)
    bus: dict = field(default_factory=dict)
    constraint_exits: set = field(default_factory=set)
    webkit_metal: set = field(default_factory=set)
    service_exits: dict = field(default_factory=dict)
    gui: dict = field(default_factory=dict)
    execs: set = field(default_factory=set)
    inputs: set = field(default_factory=set)
    boosted: dict = field(default_factory=dict)
    vote_samples: dict = field(default_factory=dict)
    stages: dict = field(default_factory=dict)
    panic: bool = False
    windows: set = field(default_factory=set)
    page_sizes: set = field(default_factory=set)
    low_free: tuple | None = None
    vm_samples: dict = field(default_factory=dict)
    app_faults: dict = field(default_factory=dict)
    gui_pids: dict = field(default_factory=dict)
    gpu_first: dict = field(default_factory=dict)
    first_vps_after_ms: int | None = None
    last_vps_queue: tuple | None = None
    first_ws_fault_after_ms: int | None = None
    ws_faults: dict = field(default_factory=dict)

    def add(self, line):
        if m := re.fullmatch(r'MARK D3 BANK ([0-8])',line):
            self.banks.add(int(m[1]))
        elif m := re.fullmatch(r'WS BSD' + r' (\d{1,10})'*7,line):
            values=tuple(map(int,m.groups()))
            pid,changes,_,_,exits,_,_=values
            if max(values)<=0xffffffff and 0<pid<0x80000000:
                self.ws_samples.append((pid,changes,exits))
        elif m := DPU.fullmatch(line):
            values=tuple(map(int,m.groups()))
            if max(values)<=0xffffffff:
                self.display_samples.append((values[3],values[4],values[6]))
        elif m := re.fullmatch(r'MARK GPU CLIENT refused=(\d{1,10}) children=(\d{1,10})',line):
            refused,children=map(int,m.groups())
            if 0<refused<=0xffffffff and children<=0xffffffff:
                self.probes[refused]=children
        elif m := re.fullmatch(r'MARK HEALTH (\d{1,2}) (\d{1,10}) ([0-9a-f]{8}) .*',line):
            slot,ms,packed=int(m[1]),int(m[2]),int(m[3],16)
            try:
                self.health[ms,slot,packed]=describe(slot,ms,packed)
            except ValueError:
                return
        elif m := START.fullmatch(line):
            values=tuple(map(int,m.groups()))
            total,failed,exec_failed,ms,kind,err,app,app_ms,procs,limit=values
            if (max(values)>0xffffffff or max(err,procs,limit)>65535 or kind>3 or
                    app>=len(APPS) or bool(kind)!=bool(err) or (not kind and ms) or
                    (not app and app_ms)):return
            if self.first_start is None:self.first_start=values
            self.latest_start=values
            if kind:self.start_errors.add((ms,kind,err))
        elif re.fullmatch(r'MARK APPERR (?:[0-9a-f]{1,8} ){5}[0-9a-f]{1,8}',line):
            ms,kind,pid,code,err,n=(int(v,16) for v in line.split()[2:])
            if not 0<err<=65535 or not n or not 0<pid<0x80000000:return
            if kind==4:self.resource_errors.add((ms,pid,code,err,n))
            elif ((kind in (1,2) and code==244 and (pid==1)==(kind==1)) or
                  (kind==3 and code==59)):self.start_errors.add((ms,kind,err))
        elif m := re.match(r'MARK VM4K ms=(\d+) ', line):
            self.last_vm = max(self.last_vm or 0, int(m[1]))
            vm = re.fullmatch(r'MARK VM4K ms=(\d{1,10}) free=(\d{1,10}) goal=(\d{1,10}) avail=(\d{1,10}) wire=(\d{1,10}) comp=(\d{1,10})', line)
            if vm and all(int(x) <= 0xffffffff for x in vm.groups()):
                now, free, target, avail, wire, comp = map(int, vm.groups())
                if target:
                    self.vm_samples[now] = free, target, comp
                if target and (not self.low_free or free < self.low_free[0]):
                    self.low_free = free, now, target, avail, wire, comp
        elif re.fullmatch(r'MARK APPFAULT (?:[0-9a-f]{1,8} ){7}[0-9a-f]{1,8}',line):
            ms,pid,code,sig,low,vm,free,reserve = (int(x,16) for x in line.split()[2:])
            if 0 < pid < 0x80000000 and sig in (10,11) and low <= 1 and vm <= 0xffffff:
                self.app_faults[ms,pid,sig] = code,low,vm,free,reserve
        elif m := re.fullmatch(r'MARK RAMWIN page=(4096|16384) span=(\d{1,8}) actual=(\d{1,8}) managed=(\d{1,8})', line):
            page, span, actual, managed = map(int, m.groups())
            if 0 < managed <= actual <= span <= (16 << 30)//page:
                self.page_sizes.add(page)
                self.windows.add((span,actual,managed))
        elif m := re.fullmatch(r'MARK WSFAULT pid=(\d{1,10}) code=([a-f0-9]{1,16}) sig=10(?: vm=(\d{1,3})/(\d{1,3})/(\d{1,3}))?', line):
            codes=tuple(int(x) for x in m.groups()[2:] if x is not None)
            if any(x>255 for x in codes):return
            if not self.ws_faults:
                self.first_ws_fault_after_ms = self.last_vm
            self.ws_faults.setdefault(m[1],(m[2],codes))
        elif m := re.fullmatch(r'MARK DATAMAP physmap=1 ptrMiB=(\d{1,6}) dataMiB=(\d{1,6}) sharedMiB=(\d{1,6})', line):
            capacities = tuple(map(int, m.groups()))
            if all(capacities):
                self.map_sizes.add(capacities)
        elif m := re.fullmatch(r'MARK KVA NOSPACE n=(\d{1,10}) range=(\d{1,3}) KiB=(\d{1,16}) flags=([0-9a-f]{1,8})', line):
            n, region, size = map(int, m.groups()[:3])
            if 0 < n <= 0xffffffff and not n & (n - 1) and region and size:
                self.no_space[n] = region, size, int(m[4],16)
        elif m := re.match(r'MARK RAM4K n=(\d+) ', line):
            self.max_data = max(self.max_data or 0, int(m[1]))
        elif m := re.match(r'MARK VPS (\d+) ', line):
            self.max_vps = max(self.max_vps, int(m[1]))
            if self.first_vps_after_ms is None:
                self.first_vps_after_ms = self.last_vm
            if q := re.search(r' ext=(\d{1,10})/(\d{1,10})$', line):
                self.last_vps_queue = tuple(map(int,q.groups()))
        elif m := re.fullmatch(r'MARK WRITE ms=(\d+) pid=(\d+) ext=([01]) kind=([id]) mib=(\d+) ([\w. -]{1,16})', line):
            key = (m[2], m[6], m[3], m[4])
            self.writers[key] = max(self.writers.get(key, 0), int(m[5]))
        elif re.fullmatch(r'MARK SERVICE (?:[0-9a-f]{1,8} ){7}[0-9a-f]{1,16}', line):
            ms,key,count,pid,status,sig,ns,code=(int(x,16) for x in line.split()[2:])
            if key<len(SERVICES) and count and 0<pid<0x80000000 and status<=255 and sig<=127:
                self.service_exits[(ms,SERVICES[key],pid)]=(count,status,sig,ns,code)
                if SERVICES[key].startswith('com.apple.WebKit') and (sig,ns,code)==(6,13,3):
                    self.webkit_metal.add(pid)
        elif m := re.fullmatch(r'MARK GUI gpu ms=(\d{1,10}) pid=(\d{1,10}) n=1', line):
            ms,pid = map(int,m.groups())
            if ms <= 0xffffffff and 0 < pid < 0x80000000:
                self.gpu_first[pid] = min(ms,self.gpu_first.get(pid,ms))
        elif m := re.fullmatch(r'MARK GUI exec ms=(\d{1,10}) pid=(\d{1,10}) (.{1,32})', line):
            ms,pid,name = int(m[1]),int(m[2]),m[3]
            if ms > 0xffffffff or not 0 < pid < 0x80000000:return
            if not name.startswith('Wallpaper') and name != 'VTDecoderXPCService':
                self.gui_pids[pid] = ms,name
                self.gui.setdefault(name,ms)
                self.execs.add((ms,name))
                return ms,name
        elif m := re.fullmatch(r'MARK LAUNCH input=(\d+) ms=(\d+) ops=\d+ busy=\d+ warm=([01])', line):
            press, vote, warm = map(int,m.groups())
            if 0 < press <= vote <= 0xffffffff and vote-press <= 501:
                self.inputs.add(press)
                self.vote_samples.setdefault((press,None),set()).add((vote,warm))
        elif m := re.fullmatch(r'MARK EXECBOOST input=(\d+) exec=(\d+) ms=(\d+) warm=([01])', line):
            press, start, vote, warm = map(int,m.groups())
            if (0 < press <= start <= vote <= 0xffffffff and start-press <= 6001
                    and vote-start <= 601):
                self.boosted.setdefault(start,set()).add(press)
                self.vote_samples.setdefault((press,start),set()).add((vote,warm))
        elif m := re.fullmatch(r'MARK (STAGEPAIR|STAGEUI|STAGE) tries=(\d+) accepted=(\d+) pages=(\d+)', line):
            tries, accepted, pages = map(int,m.groups()[1:])
            lo, hi = {'STAGEPAIR':(56,56),'STAGEUI':(15,28),'STAGE':(5,14)}[m[1]]
            # The three fields are concurrent snapshots. Drop mixed/incoherent
            # samples, rather than combining maxima from different packets.
            if (0 < tries <= 0xffffffff and accepted <= tries and pages <= 0xffffffff
                    and lo*accepted <= pages <= hi*accepted
                    and tries > self.stages.get(m[1], (0,))[0]):
                self.stages[m[1]]=(tries,accepted,pages)
        elif m := re.fullmatch(r'EXIT (\d+) (.{1,16}) status=\d+ sig=(\d+) ns=(\d+) code=([a-f0-9]+)', line):
            if m.groups()[2:] == ('9', '1', 'f'):
                self.killed.add(m[1])
            if m[3] == '10':
                self.bus[m[1]] = m[2]
            if m[2]=='com.apple.WebKit' and m.groups()[2:]==('6','13','3') and 0<int(m[1])<0x80000000:
                self.webkit_metal.add(int(m[1]))
            if m.groups()[2:] == ('9', '3', '4'):
                # OS_REASON_CODESIGNING / LAUNCH_CONSTRAINT_VIOLATION.
                # The kernel only exports a short process name.
                self.constraint_exits.add((m[1],m[2]))
        elif line.startswith('PANIC '):
            self.panic = True

    def launch_intervals(self):
        # The input marks contain no target or application window timestamp.
        # EXECBOOST can arrive after the GUI event that generated it.
        for start,name in sorted(self.execs):
            exact = self.boosted.get(start)
            if exact:
                if len(exact)==1:
                    yield name,start,start-next(iter(exact)),'EXECBOOST'
                continue
            nearby = [t for t in self.inputs if 0 <= start-t <= 6000]
            if nearby:
                yield name,start,start-max(nearby),'LAUNCH'

    def before_exit(self, ms):
        # The USB queues can reorder marks. Use device uptime within one boot.
        return min(((free,t,target,comp) for t,(free,target,comp) in self.vm_samples.items()
                    if 0 <= ms-t <= 2000),default=None)

    def desktop(self):
        """WS and DPU snapshots are in USB order, not tied to a particular exit."""
        if self.banks:
            missing=','.join(map(str,sorted(set(range(9))-self.banks)))
            yield f'D3 banks read={len(self.banks)}/9 missing={missing or "none"}'
        if self.ws_samples:
            a,b=self.ws_samples[0],self.ws_samples[-1]
            yield (f'WindowServer pid={a[0]}->{b[0]} pid_changes={a[1]}->{b[1]} '
                   f'exits={a[2]}->{b[2]} samples={len(self.ws_samples)}')
        if self.display_samples:
            a,b=self.display_samples[0],self.display_samples[-1]
            yield (f'Display programs={a[0]}->{b[0]} latches={a[1]}->{b[1]} '
                   f'lost={a[2]}->{b[2]} samples={len(self.display_samples)}')
        # Critical marks may arrive late. Each contains one coherent pair.
        # D3 samples children and the low 16 bits of refusals independently.
        # Never reconstruct a pair from separate sticky slots.
        if self.probes:
            lo,hi=min(self.probes),max(self.probes)
            yield (f'GPU probes refused={lo}->{hi} children={self.probes[lo]}->{self.probes[hi]} '
                   f'peak={max(self.probes.values())} samples={len(self.probes)}')
        for slot,label in ((24,'children'),(25,'unsupported probes16')):
            samples=sorted((ms,word&65535) for ms,i,word in self.health if i==slot)
            if samples:
                start,first=samples[0]
                end,last=samples[-1]
                yield (f'GPU D3 {label}={first}->{last} ms={start}..{end} '
                       f'peak={max(v for _,v in samples)} samples={len(samples)}')

    def report(self):
        vm = 'n/a' if self.last_vm is None else f'{self.last_vm} ms'
        data = 'n/a' if self.max_data is None else f'{self.max_data/256:.1f} MiB'
        print(f'Last VM sample {vm}, max observed Data {data} (4 KiB blocks, independent of APFS usage)')
        for ptr, private, shared in sorted(self.map_sizes):
            print(f'ARM physmap Data, kernel VA capacities MiB ptr={ptr} private={private} shared={shared}')
        if self.map_sizes and self.max_data:
            # Historical mapping cost, never an estimate of free space or RAM reclaimed.
            print(f'Previous batch layout at that sample would map {((self.max_data+62)//63)/4:.2f} MiB')
        for n, (region, size, flags) in sorted(self.no_space.items()):
            print(f'Kernel VA failure #{n}, range={region} request={size} KiB flags={flags:#x}')
        for row in self.desktop():
            print(row)
        for (ms,slot,_),detail in sorted(self.health.items()):
            if slot not in (24,25):
                print(f'Health {ms} ms [{slot}] {detail}')
        if self.latest_start:
            total,failed,exec_failed,_,_,_,app,app_ms,procs,limit=self.latest_start
            print(f'BSD spawn returns={total} errors={failed} execve errors={exec_failed} '
                  f'processes={procs}/{limit} last tracked exec={APPS[app]} at {app_ms} ms')
            changes=tuple(x-y for x,y in zip(self.latest_start[:3],self.first_start[:3]))
            if min(changes)>=0 and any(changes) and changes[1]<=changes[0]:
                print('BSD change spawn returns=+%d errors=+%d execve errors=+%d (all callers)' % changes)
        for ms,kind,err in sorted(self.start_errors):
            print(f'Start error {ms} ms {CALLERS[kind]} errno={err} (target unknown)')
        for ms,pid,code,err,n in sorted(self.resource_errors):
            print(f'Resource error {ms} ms pid={pid} syscall={code} errno={err} count={n}')
        # VM4K is the historical wire label. RAM4K counts 4 KiB blocks
        # independently of the VM granule, including on 16 KiB kernels.
        page = next(iter(self.page_sizes)) if len(self.page_sizes)==1 else None
        def vm_size(pages):
            return f'{pages * page / (1 << 20):.2f} MiB' if page else f'{pages} pages'
        if len(self.windows) == 1 and page:
            per_mib = (1 << 20) // page
            span,actual,managed = next(iter(self.windows))
            print(f'RAMWIN span/actual/managed MiB={span/per_mib:.2f}/{actual/per_mib:.2f}/{managed/per_mib:.2f} page={page} (not free memory)')
        elif self.windows:
            print('RAMWIN inconsistent readbacks, no capacity estimate')
        if self.low_free:
            free, now, target, avail, wire, comp = self.low_free
            amount = f'{free} pages ({vm_size(free)})' if page else vm_size(free)
            print(f'Min sampled free={amount} at {now} ms, goal={target} '
                  f'memorystatus_available={avail} wired={wire} compressor={comp} pages')
        if self.last_vps_queue:
            print('Last VPS external laundry=%d/%d' % self.last_vps_queue)
        if self.first_vps_after_ms is not None or self.first_ws_fault_after_ms is not None:
            print(f'Preceding VM samples (ms, receipt order only) first VPS={self.first_vps_after_ms} '
                  f'first WindowServer SIGBUS marker={self.first_ws_fault_after_ms}')
        for pid,(code,vm) in self.ws_faults.items():
            recent='/'.join(str(x) for x in vm if x) or ('no recent event' if vm else 'unavailable')
            print(f'WindowServer pid={pid} SIGBUS code=0x{code} recent VM triage (newest first)={recent}')
        print(f'VPS requests >= {self.max_vps}, starvation PIDs {len(self.killed)}, '
              f'SIGBUS PIDs {len(self.bus)}, panic observed {self.panic}')
        for name, count in Counter(self.bus.values()).most_common():
            print(f'  SIGBUS {name} {count}')
        for (ms,pid,sig),(code,low,vm,free,reserve) in sorted(self.app_faults.items()):
            recent = '/'.join(str((vm >> i) & 255) for i in (0,8,16) if (vm >> i) & 255)
            print(f'Access fault {ms} ms pid={pid} sig={sig} kern=0x{code:x} first_page={low} '
                  f'free={free} reserved={reserve} pages recent_VM={recent or "none"}')
        for (ms,name,pid),(n,status,sig,ns,code) in sorted(self.service_exits.items()):
            print(f'Service exit {name} {ms} ms pid={pid} n={n} status={status} sig={sig} ns={ns} code={code:x}')
            if sig in (10,11) and (sample := self.before_exit(ms)):
                free,t,target,comp = sample
                print(f'  {"SIGSEGV" if sig == 11 else "SIGBUS"} preceding 2 s sampled minimum '
                      f'free={vm_size(free)} at -{ms-t} ms goal={vm_size(target)} '
                      f'compressor={vm_size(comp)}')
        for pid,(ms,name) in self.gui_pids.items():
            if name in APPS[1:] or name.startswith('com.apple.WebKit.'):
                t = self.gpu_first.get(pid)
                gap = f'+{t-ms} ms' if t is not None and t >= ms else 'unobserved'
                print(f'  {name} pid={pid} exec={ms} ms first GPU submit={gap} (per connection)')
        if self.webkit_metal:
            print(f'WebKit Metal library load aborts (26C5035r, distinct PIDs) {len(self.webkit_metal)}')
        if self.constraint_exits:
            print(f'Launch constraint exits (distinct PID/short name) {len(self.constraint_exits)}')
            for name,count in Counter(name for _,name in sorted(self.constraint_exits)).most_common():
                print(f'  {name} {count}')
        for name, ms in self.gui.items():
            print(f'  first exec {name} {ms} ms')
        for name, start, delta, source in self.launch_intervals():
            print(f'  {name} exec={start} ms, nearby {source} input gap={delta} ms (target and window time unknown)')
        for tag, (tries, accepted, pages) in sorted(self.stages.items()):
            print(f'  {tag} tries={tries} admitted={accepted} pages={pages} (enqueue samples only)')
        for (pid, name, ext, kind), size in sorted(self.writers.items(), key=lambda x: -x[1]):
            print(f'  logical MiB >= {size} {name} pid={pid} ext={ext} kind={kind}')


def sessions(lines):
    result = {}
    for line in lines:
        m = re.fullmatch(r'(\d+) (?:tick=\d+ (?:#(?:critical-|priority-)?\d+ )?)?((?:START |MARK |EXIT |PANIC |WS BSD |DPU COUNTS ).*)', line.rstrip())
        if m:
            if m[1] not in result:
                result[m[1]]=Session()
            result[m[1]].add(m[2])
    return result


if __name__ == '__main__':
    for path in sys.argv[1:]:
        with Path(path).open(errors='replace') as source:
            for key, session in sessions(source).items():
                print(f'{path} USB {key}')
                session.report()
