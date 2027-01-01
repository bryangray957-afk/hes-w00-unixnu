"""Exercise the exact manifest transformation and both packed timing policies."""
from pathlib import Path
import runpy
import struct
import hes_hygiene as h
import hes_board

profile=runpy.run_path(str(Path(__file__).with_name('test-hes-board.py')))['create_profile']

def reject(fn,*args):
    try:
        fn(*args)
    except ValueError:
        return
    raise AssertionError('invalid timing profile accepted')

reject(h.tracing,{'HES_HYGIENE_TRACE':'false'})
for edge in (False,True):
    for trace in (False,True):
        env=profile()
        env.update(HES_BALDUR_SRGB='0',HES_HYGIENE_TRACE=str(int(trace)),HES_EDGE_INPUT=str(int(edge)),
                   HES_EDGE=str(int(edge)),HES_C4=str(int(edge)))
        manifest=hes_board.settings(env,'VerifiedRoot.OwnerBootSet.v1','a'*96,'b'*64)
        args=manifest['payload']['kernel_args']
        defaults={k:struct.pack('<I',v) for k,v in manifest['adt']['defaults']['u32'].items()}
        tree={('defaults',):defaults}
        chosen=manifest['adt']['chosen']
        if not trace:
            values=chosen['machine-timeouts']['u64']
            assert {k:v*24//1_000_000 for k,v in values.items()}=={
                'interrupt-masked':840000,'interrupt-masked-b':192000,
                'sched-preemption':360000,'sched-preemption-b':360000}
            tree[h.NODE]={'name':b'machine-timeouts\0',**{k:struct.pack('<Q',v) for k,v in values.items()}}
            for key in values:
                for broken in (b'',bytes(4),bytes(8)):
                    row={**tree[h.NODE],key:broken}
                    reject(h.verify_tree,args,{**tree,h.NODE:row},edge,trace)
            for key in ('global-scale','sched-preemption-scale','interrupt-masked-b-scale','interrupt-masked-debug-mode'):
                row={**tree[h.NODE],key:bytes(4)}
                reject(h.verify_tree,args,{**tree,h.NODE:row},edge,trace)
        else:
            assert 'machine-timeouts' not in chosen
            reject(h.verify_tree,args,{**tree,h.NODE:{}},edge,trace)
        h.verify_tree(args,tree,edge,trace)
        assert (h.GUARD in defaults)==(not trace)
        reject(h.verify,args,{**defaults,h.GUARD:bytes(4)},edge,trace)
        reject(h.verify,args+[h.GUARD+'=1'],defaults,edge,trace)
        reject(h.verify_tree,args,{**tree,('machine-timeouts',):{}},edge,trace)
        assert ('validation_disables=0x1000' if trace else 'validation_disables=0x1400') in args
        assert ('ml-timeout-interrupt-masked-b=8000000000' in args)==trace
        assert ('hes-irq-trace=1' in args)==trace
        assert ('hes-preempt-trace=1' in args)==(trace and not edge)
        assert ('hes-preempt-trace' in defaults)==(trace and edge)
        conflict=[a if not a.startswith('validation_disables=') else h.mask(not trace) for a in args]
        reject(h.verify,conflict,defaults,edge,trace)
        for extra in ('wdt=-1','validation_disables=0','hes-preempt-trace=1','hes-irq-trace=1',
                      'ml-timeout-global-scale=0','ml-timeout-sched-preemption=0','serverperfmode=1',
                      '-enable_kprintf_spam','ml-timeout-interrupt-masked-b-scale=0'):
            reject(h.verify,args+[extra],defaults,edge,trace)
        reject(h.verify,[a if not a.startswith('validation_disables=') else 'validation_disables=0x11040'
                         for a in args],defaults,edge,trace)
        reject(h.verify,args,dict(defaults,**{'hes-preempt-trace':b'1'}),edge,trace)
print('HES desktop timing: SMP and EDGE daily / trace, masks, timeout and DT conflicts OK')
