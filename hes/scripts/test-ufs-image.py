"""Check the linked read path directly in a packed HES desktop boot image."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

import hes_lzma

sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'upstream/kits/XnuPrelink'))
from kc_image import Image


def inspect(kernel):
    image=Image(kernel.read_bytes())
    nm=subprocess.check_output(['xcrun','nm','-n',kernel],text=True)
    symbols={int(a,16):name for a,name in re.findall(r'(?m)^([0-9a-f]+) [SsTtBb] (\S+)$',nm)}
    def bounds(prefix):
        start,=[a for a,name in symbols.items() if name.startswith(prefix)]
        return start,min(a for a in symbols if a>start)
    def calls(prefix,target):
        start,end=bounds(prefix)
        count=0
        for pc in range(start,end,4):
            op=int.from_bytes(image.read(pc,4),'little')
            if op>>26!=0x25:
                continue
            offset=(((op&0x3ffffff)^0x2000000)-0x2000000)*4
            count+=target in symbols.get(pc+offset,'')
        return count
    assert calls('__ZN9HesWindow7runRead','_hesWideClient')>=2
    if '__ZL11hesUfsViews' in symbols.values():
        clients=['_hesWideClient']
        if '_hesRootClient' in symbols.values():
            clients.append('_hesRootClient')
            assert calls('__ZN9HesWindow7runRead','_hesRootClient')==1
            for routine in ('HesUfsDomain7mapRoot','hesEnqueueRoot','hesWaitSlot',
                            'HesUfsDomain7release','_hesWideRelease'):
                assert calls('_hesRootClient',routine)==1,routine
            root='__ZN12HesUfsDomain7mapRoot'
            # Clang can duplicate the unlock into separate branches for
            # report / no report. Verify the path balance to every return.
            start,end=bounds(root)
            pending=[(start,0)]
            seen=set()
            released=set()
            returned=False
            while pending:
                pc,state=pending.pop()
                if (pc,state) in seen:continue
                seen.add((pc,state))
                assert start<=pc<end,(hex(pc),state)
                op=int.from_bytes(image.read(pc,4),'little')
                def branch(bits,shift=0):
                    sign=1<<(bits-1)
                    return pc+4*((((op>>shift)&(2*sign-1))^sign)-sign)
                if op>>26==0x25:
                    name=symbols.get(branch(26),'')
                    if name=='_lck_mtx_lock':
                        assert state==0
                        state=1
                    if name=='_lck_mtx_unlock':
                        assert state==1
                        state=2
                        released.add(pc)
                    if name=='_hes_record':assert state==2
                    if name=='___stack_chk_fail':continue
                elif op>>26==5:
                    pending.append((branch(26),state))
                    continue
                elif (op&0xff000010)==0x54000000 or (op&0x7e000000)==0x34000000:
                    pending.append((branch(19,5),state))
                elif op&0x7e000000==0x36000000:
                    pending.append((branch(14,5),state))
                elif op in (0xd65f03c0,0xd65f0fff,0xd65f0bff):
                    assert state==2
                    returned=True
                    continue
                else:
                    assert op&0xfe000000!=0xd6000000,hex(op)
                pending.append((pc+4,state))
            assert returned and calls(root,'_lck_mtx_lock')==1
            assert len(released)==calls(root,'_lck_mtx_unlock')
            # Follow only admission helpers directly called from this path.
            # New kernels can share stageRoots with completed revocations.
            def admission(prefix):
                for name in ('__ZN6hesufs7CanoeS18mapRootsI12HesUfsDomain',
                             '__ZN6hesufs7CanoeS110stageRootsI12HesUfsDomain',
                             '__ZN6hesufs9CanoeIova7mapRootINS_7CanoeS13OpsI12HesUfsDomain'):
                    n=calls(prefix,name)
                    assert n<=1,(prefix,name,n)
                    if n:
                        prefix=name
                for routine in ('Tables16mapCoherentPages','CanoeS13OpsI12HesUfsDomainE6update'):
                    assert calls(prefix,routine)==1,(prefix,routine)
            admission(root)
            if b'MARK ROOT BATCH ' in image.data:
                release='__ZN12HesUfsDomain7release'
                helper='__ZN6hesufs7CanoeS111releaseManyI12HesUfsDomain'
                admission(helper if calls(release,helper) else release)
                print('Root installs: independent and combined release paths linked')
        for client in clients:
            # Clang specializes the common VA validation helper once per
            # caller. Follow the actual BL, not a similarly named symbol.
            paths=[s for s in symbols.values() if s.startswith('__ZL18hesClientAddresses')
                   and client[1:] in s and calls(client,s)==1]
            assert len(paths)<=1
            check=paths[0] if paths else client
            for target in ('_pmap_valid_page','_pmap_cache_attributes','_phystokv',
                           '_mmu_kvtop_wpreflight','_ml_vtophys'):
                assert calls(check,target),(client,target)
        print('Pinned client pages: managed RAM, cache, writable aperture and mapped fallback checks linked')
    installs=calls('_hesWideClient','HesUfsDomain3map')
    # The login/staging variant adds a final bool to the dual-PRD ABI.
    dual_prd=any(s.startswith('__ZL12hesQueueRead') and s.endswith(('7ScatterEy','7ScatterEyb'))
                 for s in symbols.values())
    if dual_prd:
        assert installs==1
        for target in ('hesQueueRead','hesWaitSlot','_hesWideRelease'):
            assert calls('_hesWideClient',target)==1,target
        for routine in ('__ZL12hesQueueRead','__ZL11hesWaitSlot','_hesWideRelease'):
            assert calls(routine,'_lck_mtx_lock')==1,routine
        # The queue can also issue two independently owned staged loans.
        assert calls('__ZL12hesQueueRead','Pool6submit')==2
        for routine in ('__ZN13CanoeDispatch4Lane7execute','__ZN13CanoeDispatch3run'):
            assert calls(routine,'CanoeMcq11directReady')==1,routine
        print('Direct pair: one queue call, wait and release, both MCQ paths check the PRDs')
    else:
        assert calls('_hesWideClient','hesQueueRead')>=2
        assert calls('_hesWideClient','hesWaitSlot')>=2
    if installs==1:
        # One transaction for a pair still needs two distinct leases,
        # cleanup for a failed second install, and a single lock per phase.
        acquire='__ZN12HesUfsDomain3map'
        revoke='__ZN12HesUfsDomain7release'
        assert calls('_hesWideClient','HesUfsDomain7release')==1
        for routine in (acquire,revoke):
            assert calls(routine,'_lck_mtx_lock')==1
            assert calls(routine,'_lck_mtx_unlock')==1
        assert calls(acquire,'CanoeIova3map')==2
        assert calls(acquire,'CanoeIova7release')==1
        assert calls('__ZN6hesufs9CanoeIova3mapINS_7CanoeS13OpsI12HesUfsDomain','Tables16mapCoherentPages')==1
        release_many='__ZN6hesufs7CanoeS111releaseManyI12HesUfsDomain'
        # With a single call site clang may inline releaseMany into the lock wrapper.
        if any(name.startswith(release_many) for name in symbols.values()):
            assert calls(revoke,'CanoeS111releaseMany')>=1
        else:
            release_many=revoke
        io_release='__ZN6hesufs9CanoeIova7releaseINS_7CanoeS13OpsI12HesUfsDomain'
        if calls(release_many,io_release):
            assert calls(release_many,io_release)==2
            assert calls(io_release,'CanoeS13OpsI12HesUfsDomainE6update')==1
        else:
            assert calls(release_many,'CanoeS13OpsI12HesUfsDomainE6update')==2
        # Releases now use the ArmSmmu4K leaf path inlined into update: one
        # TLBIVAL (+0x620) per released page, ASID fallback for large ranges.
        update='__ZN6hesufs7CanoeS13OpsI12HesUfsDomainE6update'
        assert calls(update,'syncAsidI12HesUfsDomain')==0
        us,ue=bounds(update)
        tlbival=sum((int.from_bytes(image.read(pc,4),'little')&0xffc00000)==0x91000000 and
                    ((int.from_bytes(image.read(pc,4),'little')>>10)&0xfff)==0x620
                    for pc in range(us,ue,4))
        assert tlbival==1
        if not dual_prd:
            assert calls('_hesWideClient','_hesWideRelease')==2
        print('Joined S1 path: leaf invalidation, rollback and one lock per phase linked')
    else:
        # Historical single-slice lock path, e.g. 3a8KqC.
        assert installs>=2
        assert calls('__ZN12HesUfsDomain3map','Tables16mapCoherentPages')
    assert calls('_hesWideAfterProbe','CanoeIts5setup')
    assert calls('_hesWideAfterProbe','CanoeS110installMsi')
    assert calls('_hesWideAfterProbe','CanoeRsc8transfer')
    start,end=bounds('__ZL12hesReadTasks')
    # LP64 task with three priority handles and a 24-byte completion.
    assert end-start==64*88,(start,end)
    print('Packed HES kernel: 64 asynchronous tasks, two S1 mappings, SQ/CQ, ITS, MSI and RSC calls present')
    if dual_prd:
        emulator=Path(__file__).resolve().parents[2]/'private/shim-test/bin/python'
        if emulator.is_file():
            subprocess.run([emulator,'-B',Path(__file__).with_name('test-ufs-linked.py'),kernel],check=True)
            if b'MARK THP EDGE ISR\0' in image.data:
                assert b'MARK THP EDGE LATCH\0' in image.data and b'MARK THP LEVEL LOW\0' in image.data
                assert b'REJECT\0' in image.data and '__ZN3hes6Goodix8identifyEv' in nm
                subprocess.run([emulator,'-B',Path(__file__).with_name('test-goodix-linked.py'),kernel],check=True)
        else:
            print('Linked ARM64 UFS execution skipped (local Unicorn environment unavailable)')


if __name__=='__main__':
    if not __debug__:
        raise SystemExit('requires assertions')
    path=Path(sys.argv[1])
    if path.is_dir():
        path,=(path/'release').glob('*Render-boot_a.img')
    boot=path.read_bytes()
    assert boot.startswith(b'ANDROID!') and len(boot)==0x2702000
    with tempfile.TemporaryDirectory() as tmp:
        work=Path(tmp)
        (work/'packed').write_bytes(boot[0x102000:])
        hes_lzma.decode(work/'packed',work/'fat.img')
        with (work/'kernel.macho').open('xb') as out:
            subprocess.run(['mtype','-i',work/'fat.img','::EFI/UniXNU/Payloads/kernel.macho'],stdout=out,check=True)
        inspect(work/'kernel.macho')
