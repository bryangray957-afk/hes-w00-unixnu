"""Replay the interrupt-mask and preemption timeouts on the built ARM64 kernel."""
import argparse, os
import re
import struct
import subprocess
import sys
import tempfile
import tomllib
from pathlib import Path

from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_UNMAPPED
from unicorn.arm64_const import (
    UC_CPU_ARM64_MAX, UC_ARM64_REG_SP, UC_ARM64_REG_PC, UC_ARM64_REG_LR,
    UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_X2, UC_ARM64_REG_PSTATE,
)
import hes_lzma
sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'upstream/kits/XnuPrelink'))
from kc_image import Image


def preempt(cpu,addr,thread,stack,slide,load,write,read,preempt_offset):
    """Execute the linked collector, substituting per-CPU state and clock only."""
    x=UC_ARM64_REG_X0
    first='hes_preempt_first'
    traced=first in addr
    start=5726576231
    gross=5726752906-start
    net=171840  # 7.160 ms to the resolution printed on the panel
    write('sched_preemption_disable_debug_mode',2,4)
    if traced:
        write('hes_preempt_slow',0,4)
        write(first,0,24)
        if 'hes_preempt_claimed' in addr:write('hes_preempt_claimed',0,4)
    stubs={addr['current_thread']:thread,addr['current_percpu_base']:0,
           addr['ml_set_interrupts_enabled_with_debug']:0}
    panic=[]
    def step(uc,pc,size,arg):
        if pc==addr['kern_timeout_try_panic']:
            assert uc.reg_read(x)==1 and uc.reg_read(x+4)==limit
            assert uc.mem_read(uc.reg_read(x+2),24)==snapshot[:24]
            panic.append(True)
            uc.emu_stop()
            return
        if pc==addr['kern_timeout_end']:
            p=uc.reg_read(x)
            load(uc,0,p,88,0,None)
            load(uc,0,p+87,1,0,None)
            uc.mem_write(p,snapshot+bytes(8))
        elif pc in stubs:
            uc.reg_write(x,stubs[pc])
        else:
            return
        uc.reg_write(UC_ARM64_REG_PC,uc.reg_read(UC_ARM64_REG_LR))
    hook=cpu.hook_add(UC_HOOK_CODE,step)
    limit=0
    snapshot=b''
    def run(elapsed,interrupts,stop,*,threshold=120000,enabled=True,site=0x0bcac414):
        nonlocal limit,snapshot
        limit=threshold
        snapshot=struct.pack('<10Q',start,start+elapsed,interrupts,0,0,0,0,0,0x08114004,0x08f07c10)
        panic.clear()
        write('sched_preemption_disable_threshold_mt',threshold)
        if traced:write('hes_preempt_trace',int(enabled),1)
        write(thread+preempt_offset,0x80000000,4)
        cpu.reg_write(UC_ARM64_REG_SP,stack)
        cpu.reg_write(UC_ARM64_REG_LR,site)
        cpu.reg_write(UC_ARM64_REG_PSTATE,0x3c5)
        cpu.emu_start(addr['_collect_preemption_disable_measurement'],site,count=512)
        assert bool(panic)==stop,(elapsed,interrupts,stop,hex(cpu.reg_read(UC_ARM64_REG_PC)))
        if not stop:
            assert cpu.reg_read(UC_ARM64_REG_PC)==site and cpu.reg_read(UC_ARM64_REG_SP)==stack
            assert not any(cpu.mem_read(thread+preempt_offset,4))
    run(119999,0,False)
    run(gross,gross-119999,False)
    run(gross,gross-net,True,enabled=False)
    for ticks in (292464,359999,360000,360001):
        run(ticks,0,ticks>=360000,threshold=360000,enabled=False)
    run(370000,10001,False,threshold=360000,enabled=False)
    run(370000,10000,True,threshold=360000,enabled=False)
    if traced:
        assert not read('hes_preempt_slow',4)
        if 'hes_daily_guard' in addr:
            write('hes_daily_guard',1,4)
            run(360000,0,True,threshold=360000,enabled=True)
            run(360000,0,True,threshold=350000,enabled=False)
            for n in (359999,360000,599999,600000,839999,840000):
                run(n+8,8,n==840000,threshold=360000,enabled=False)
            assert read('hes_preempt_slow',4)==4
            assert read(first,4)==360000
            assert int.from_bytes(cpu.mem_read(addr[first]+24,4),'little')==600000
            write('hes_daily_guard',0,4)
            write('hes_preempt_slow',0,4)
            write('hes_preempt_claimed',0,4)
            write(first,0,48)
            print('Daily preemption: 15/25 ms events, 35 ms hard ceiling and mismatched policy OK')
        run(gross,gross-net,False)
        record=struct.pack('<6I',net,gross,0,0x08114000-slide,0x08f07c0c-slide,0x0bcac410-slide)
        assert cpu.mem_read(addr[first],24)==record,cpu.mem_read(addr[first],24).hex()
        run(120000,0,False,site=0x08120004)
        run(239999,0,False)
        if 'hes_preempt_claimed' in addr:
            run(295296,2832,False)  # 12.304 gross, 12.186 net at 24 MHz
            long_record=struct.pack('<II',292464,295296)+record[8:]
            run(240000,0,False)
            run(359999,0,False)
            run(360000,0,True)
            assert cpu.mem_read(addr[first]+24,24)==long_record
            print('Preemption: 12.186 ms resumed, second record retained, 15 ms panic OK')
        else:
            run(240000,0,True)
            run(295296,2832,True)
            print("Preemption: 12.186 ms triggered previous panic path")
        run(gross,gross-net,True,threshold=130000)
        run(gross,gross-net,False,threshold=0)
        assert read('hes_preempt_slow',4)==(6 if 'hes_preempt_claimed' in addr else 3) and cpu.mem_read(addr[first],24)==record
        print('Preemption: 176675 gross / 171840 net resumed, first trace immutable, 5/10 ms edges, opt-out and custom threshold OK')
    else:
        print('Original collector reproduced 7.160 ms net preemption panic at 5 ms limit')
    cpu.hook_del(hook)


def replay(path, legacy, events=None):
    image=Image(path.read_bytes())
    nm=subprocess.check_output(['xcrun','nm',path],text=True)
    symbols={name:int(addr,16) for addr,name in re.findall(r'^([0-9a-f]+) [SsTtDdBb] _(\w+)$',nm,re.M)}
    assert ('hes_irq_peak' in symbols) != legacy
    if events:
        import hes_irq_site
        with events.open() as lines:
            for row in hes_irq_site.report(image, lines):
                print(row)
    # Relocate together for the emulator. XNU sees the same PC-relative offsets.
    high=symbols['ml_set_interrupts_enabled'] & ~0xffffffff
    addr={k:v-high for k,v in symbols.items() if v>>32==high>>32}
    thread,stack,cpu_data=0x30000000,0x30008000,0x30001000
    cpu=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
    mapped=set()
    def load(uc,access,p,size,value,unused):
        page=p & ~4095
        full=high | page
        assert any(lo<=full<hi for lo,hi in image.mapped()),hex(full)
        if page not in mapped:
            uc.mem_map(page,4096)
            mapped.add(page)
            try:
                data=image.read(full,4096)
            except ValueError:
                assert any(s['va']+s['filesize']<=full<s['va']+s['size'] for s in image.segments)
            else:
                uc.mem_write(page,data)
        return True
    cpu.hook_add(UC_HOOK_MEM_UNMAPPED,load)
    cpu.mem_map(thread,65536)
    def write(p,val,n=8):
        if isinstance(p,str):
            p=addr[p]
            load(cpu,0,p,n,0,None)
        cpu.mem_write(p,val.to_bytes(n,'little'))
    def read(p,n=8):
        return int.from_bytes(cpu.mem_read(addr[p],n),'little')

    # AMP adds 8 bytes before the timer and machine-dependent fields.
    # Confirm the offsets by executing the timer call and preemption clear.
    offset=8 if 'sched_edge_dispatch' in addr else 0
    irq_snapshot=thread+0x1a0+offset
    write(thread+0x220+offset,cpu_data)
    write('vm_kernel_slid_base',0x07000000)
    write('vm_kernel_slid_top',0x18000000)
    slide=0x4000
    write('vm_kernel_slide',slide)
    preempt(cpu,addr,thread,stack,slide,load,write,read,0x228+offset)
    write('debug_cpu_performance_degradation_factor',1,4)
    write('stackshot_interrupt_masked_timeout',0xf9999)
    write('interrupt_masked_debug_mode',2,4)
    if not legacy:
        write('hes_irq_peak',0)
        write('hes_irq_slow',0,4)
    # Substitute only the test thread, clock and scheduler state. Stop at the
    # original timeout reporter. Actual mask logic, atomics and calls execute.
    stubs={addr['current_thread']:thread,addr['stackshot_active']:0,
           addr['get_preemption_level']:1,addr['kern_timeout_end']:0}
    start=2024184991
    result=[]
    def step(uc,pc,size,unused):
        if pc==addr['__ml_trigger_interrupts_disabled_handle']:
            result.append(('timeout',uc.reg_read(UC_ARM64_REG_X2)))
            uc.emu_stop()
        elif pc in stubs:
            if pc==addr['kern_timeout_end']:
                assert uc.reg_read(UC_ARM64_REG_X0)==irq_snapshot
            uc.reg_write(UC_ARM64_REG_X0,stubs[pc])
            uc.reg_write(UC_ARM64_REG_PC,uc.reg_read(UC_ARM64_REG_LR))
    cpu.hook_add(UC_HOOK_CODE,step)
    def run(ticks,action,*,trace=True,limit=12000,site=0x08220004,handler=False,stackshot=False):
        result.clear()
        stubs[addr['stackshot_active']]=int(stackshot)
        write('interrupt_masked_timeout',limit)
        if not legacy:write('hes_irq_trace',int(trace),1)
        write(irq_snapshot,start)
        write(irq_snapshot+8,start+ticks)
        cpu.reg_write(UC_ARM64_REG_SP,stack)
        cpu.reg_write(UC_ARM64_REG_LR,site)
        cpu.reg_write(UC_ARM64_REG_X0,thread if handler else 1)
        cpu.reg_write(UC_ARM64_REG_X1,1)
        cpu.reg_write(UC_ARM64_REG_PSTATE,0x3c5)
        entry='ml_handle_interrupt_handler_duration' if handler else 'ml_set_interrupts_enabled'
        cpu.emu_start(addr[entry],site,count=512)
        if not result:
            assert cpu.reg_read(UC_ARM64_REG_PC)==site and cpu.reg_read(UC_ARM64_REG_SP)==stack
            if not handler:
                assert not (cpu.reg_read(UC_ARM64_REG_PSTATE)&0x1c0)
            result.append(('resume',0))
        assert result==[action],(ticks,result,action)
    resume=('resume',0)
    panic=('timeout',0)
    real=2024198161-start
    run(11999,resume)
    run(real,panic,trace=False)
    for threshold in (840000,192000):
        for handler in (False,True):
            run(threshold-1,resume,trace=False,limit=threshold,handler=handler)
            run(threshold,('timeout',int(handler)),trace=False,limit=threshold,handler=handler)
    if legacy:
        print('Original image reproduced masked interrupt timeout at 13170 ticks')
        return
    if 'hes_daily_guard' in addr:
        write('hes_daily_guard',1,4)
        write('hes_irq_handlers',0,4)
        run(192000,panic,limit=192000)
        run(192000,panic,trace=False,limit=191999)
        run(0xf9999,('timeout',2),trace=False,limit=192000,stackshot=True)
        for handler in (False,True):
            for n in (191999,192000,839999,840000):
                run(n,resume if n<840000 else ('timeout',int(handler)),
                    trace=False,limit=192000,handler=handler)
            run(840000,('timeout',int(handler)),trace=False,limit=840000,handler=handler)
        assert read('hes_irq_slow',4)==4 and read('hes_irq_handlers',4)==2
        assert read('hes_irq_peak')>>32==839999
        write('hes_irq_slow',0,4)
        write('hes_irq_peak',0)
        write('hes_daily_guard',0,4)
        print('Daily IRQ: 8 ms event, ordinary + handler 35 ms hard ceiling and stackshot OK')
    run(12000,resume)
    assert read('hes_irq_slow',4)==1
    run(real,resume,site=0x08110004)
    assert read('hes_irq_peak')==(real<<32)|(0x08110000-slide),hex(read('hes_irq_peak'))
    run(12500,resume)
    assert read('hes_irq_peak')==(real<<32)|(0x08110000-slide)
    run(real,panic,limit=13000)
    run(real,('timeout',1),handler=True)
    run(0xf9999,('timeout',2),stackshot=True)
    run(0xd0000,panic)
    assert read('hes_irq_slow',4)==3
    run(0xcffff,resume,site=0x20000004)
    assert read('hes_irq_slow',4)==4 and read('hes_irq_peak')==0xcffff<<32
    print('Masked interrupt replay: 13170 ticks restored DAIF, peak site verified, handler, stackshot, hard limit and opt-out retained')


if __name__=='__main__':
    if not __debug__:raise SystemExit('requires assertions')
    p=argparse.ArgumentParser()
    p.add_argument('path',type=Path)
    p.add_argument('--legacy',action='store_true')
    p.add_argument('--events',type=Path,help='events.txt from the same boot image for F6/F8 symbol lookup')
    args=p.parse_args()
    path=args.path
    if path.is_dir():path,=(path/'release').glob('*Render-boot_a.img')
    if path.suffix=='.macho':
        replay(path,args.legacy,args.events)
    else:
        with tempfile.TemporaryDirectory() as d:
            t=Path(d)
            boot=path.read_bytes()
            assert boot.startswith(b'ANDROID!') and len(boot)==0x2702000
            (t/'packed').write_bytes(boot[0x102000:])
            hes_lzma.decode(t/'packed',t/'fat.img')
            def get(name):
                return subprocess.check_output(['mtype','-i',t/'fat.img','::EFI/UniXNU/'+name])
            cfg=tomllib.loads(get('unixnu.toml').decode())
            entry,=[e for e in cfg['entry'] if e['id']==cfg['boot']['default']]
            flags=entry['args'].split()
            assert 'timebase-hz=24000000' in flags
            from hes_persona_adt import parse
            tree=parse(get(entry['path']+'.adt'))
            import hes_hygiene
            hes_hygiene.verify_tree(flags,tree,'armcpu-edge=1' in flags,hes_hygiene.tracing())
            assert not any(f.split('=')[0] in ('interrupt-masked-debug-mode','wdt','sched_preemption_disable_debug_mode') for f in flags)
            kernel=t/'kernel.macho'
            data=get(entry['path'])
            kernel.write_bytes(data)
            replay(kernel,args.legacy,args.events)
