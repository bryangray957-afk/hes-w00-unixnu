"""Match ARM scheduling instrumentation to the actual XNU feature mask."""
import os
import struct

IRQ='hes-irq-trace'
PREEMPT='hes-preempt-trace'
GUARD='hes-daily-guard'
TIMEOUT='ml-timeout-interrupt-masked-b'
# osfmk/kern/debug.h. Never disable either duration check. Skip only the
# auxiliary PMCs on daily builds and keep the separate MADVISE_FREE choice.
PMC=0x400
BASE=0x1000
LIMIT='8000000000'
NODE=('chosen','machine-timeouts')
# machine_timeout_bsd_init() starts again from the built-in defaults.
# Supply both runs, in picoseconds. The boot IRQ ceiling stays below the
# desktop 0xd0000 ticks. Steady-state sampling starts at 8/15 ms, with
# an explicit board guard retaining a 35 ms upper bound for both.
DAILY={'interrupt-masked':35_000_000_000,'interrupt-masked-b':8_000_000_000,
       'sched-preemption':15_000_000_000,'sched-preemption-b':15_000_000_000}

def tracing(env=None):
    env=os.environ if env is None else env
    mode=env.get('HES_HYGIENE_TRACE','0')
    if mode not in ('0','1'):
        raise ValueError('HES_HYGIENE_TRACE must be 0 or 1')
    return mode=='1'

def mask(trace):
    return f'validation_disables={BASE if trace else BASE|PMC:#x}'

def verify(args,defaults,edge,trace):
    """Reject a request made unreachable by static_if or arm_init."""
    placed=edge and trace
    expected={
        'validation_disables':[mask(trace)],
        IRQ:[IRQ+'=1'] if trace else [],
        PREEMPT:[PREEMPT+'=1'] if trace and not placed else [],
        GUARD:[],
        TIMEOUT:[TIMEOUT+'='+LIMIT] if trace else [],
        'wdt':[], 'interrupt-masked-debug-mode':[], 'sched_preemption_disable_debug_mode':[],
        'serverperfmode':[], '-enable_kprintf_spam':[],
    }
    for token in args:
        key=token.partition('=')[0]
        if key.startswith('ml-timeout-') and key!=TIMEOUT:
            raise ValueError('unexpected timeout override '+key)
    for key,values in expected.items():
        actual=[v for v in args if v.partition('=')[0]==key]
        if actual!=values:
            raise ValueError(f'Unexpected desktop timing setting: {key}')
        if defaults is not None:
            dt=struct.pack('<I',1) if ((placed and key==PREEMPT) or (not trace and key==GUARD)) else None
            if defaults.get(key)!=dt:
                raise ValueError(f'Unexpected timing default: {key}')

def verify_tree(args,tree,edge,trace):
    """Check the complete effective policy, including DT scale and mode overrides."""
    verify(args,tree['defaults',],edge,trace)
    if ('machine-timeouts',) in tree:
        raise ValueError('ambiguous base timeout overrides')
    if trace:
        if NODE in tree:raise ValueError('trace must use the XNU sampling thresholds')
        return
    expected={'name':b'machine-timeouts\0',**{k:struct.pack('<Q',v) for k,v in DAILY.items()}}
    if tree.get(NODE)!=expected:
        raise ValueError('wrong early or late HES duration limits')
