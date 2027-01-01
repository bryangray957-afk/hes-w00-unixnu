"""Replay daily profiles, verify fixed DT areas and reject conflicting declarations."""
from pathlib import Path
import argparse
import copy
import hashlib
import json
import os
import shutil
import subprocess
import tempfile
import tomllib
import hes_board as board
import hes_memory as m
import hes_identity as identity

def check_unit():
    with tempfile.TemporaryDirectory() as temp:
        root=Path(temp).resolve()
        probe=root/'private/fastboot-lab/0000000000000000-probe.jsonl'
        target=root/'private/hes16/usb-fastboot-target.json'
        env={'HES_UNIT_RECORD':probe.name}
        example='ABC0123456789XYZ'
        row=json.dumps(dict(event='start',mode='probe',serial=example)).encode()
        for path in (target,probe):
            path.parent.mkdir(parents=True)
            path.touch(mode=0o600)
        target.write_text(json.dumps(dict(serial_sha256=hashlib.sha256(example.encode()).hexdigest())))
        def reject(options=env):
            try:identity.unit(options,root)
            except ValueError as e:
                assert example not in str(e)
                return
            raise AssertionError('unsafe serial input accepted')
        assert identity.unit({},root) is None
        probe.write_bytes(row+b'\n{"event":"end"}\n')
        assert identity.unit(env,root)==example.encode()+b'\0'
        reject({'HES_UNIT_RECORD':'../'+probe.name})
        for bad in (row+b'\n'+row,row.replace(b'{',b'{"serial":"x",'),row+b'\nnull',
                    row.replace(b'probe',b'flash'),row.replace(b'ABC',b'abc'),
                    row.replace(b'ABC',b'A B'),b' '*65537,b'',b'!'):
            probe.write_bytes(bad)
            reject()
        probe.write_bytes(row)
        for path in (probe,target):
            path.chmod(0o640)
            reject()
            path.chmod(0o600)
            extra=path.with_suffix('.extra')
            os.link(path,extra)
            reject()
            extra.unlink()
            path.rename(extra)
            path.symlink_to(extra)
            reject()
            path.unlink()
            extra.rename(path)
        assert identity.unit(env,root)==example.encode()+b'\0'
    print('Paired display identity, privacy, ambiguity and file binding checks OK')

def create_profile():
    keys='''DAILY SYSTEM_ROOT ACTIVE_BATCH DATA_ROOT DESKTOP OFFLINE_OD METAL DPU TABLET_UI STORE_PROBE QUIET_BOOT
    HWSCHED_RENDER HWSCHED_PROBE A840_ONLY PERSONA_DIAG AUTO_LOGIN HIGH_RAM VM16K ALB_DAILY EDGE EDGE_INPUT
    C4 IDLE_POWER APP_BASELINE REUSE_M6 UFS_MCQ UFS_WIDE BALDUR_DESKTOP EXTERNAL_SEED VIDEO AIR_PACK
    INTF_120 FRAME_FLOW DESKTOP_POOL READY_TEXTURES WS_TRIPLE FIXED_REFRESH FAST_PRESENT UNOCCLUDED NO_ISLAND
    BALDUR_SRGB WS_OVERLAP GUARDED_SCANOUT CLIENT_PRESENT WS_FENCE TILE_BOUNDS UI_PASSES SLICE_FENCE PASS_CHAIN
    WIDE_PASSES TURNIP_PASSES PASS_COST TILE_ORDER FETCH_RUNS ORDERED_PREFIX SINGLE_RESET PARALLEL_RESET'''
    result={'HES_'+k:'1' for k in keys.split()}
    result.update(HES_ISOLATE_DEXT='hid',HES_RENDER_VERSION='31')
    return result

def check(previous=None):
    check_unit()
    import hes_owner_check as check_owner
    pins=bytes(range(256))*(check_owner.PIN_BYTES//256)
    domain,owner=board.owner_set(pins)
    assert domain.encode()+b'\0'==check_owner.DOMAIN and owner==check_owner.wire(pins)
    body=owner[len(check_owner.DOMAIN):]
    assert len(body)==98 and body[0]==1 and body[49]==2
    # s8D7On omitted both bytes. A self-hash of that file is insufficient.
    bad=check_owner.DOMAIN+body[1:49]+body[50:]
    assert hashlib.sha384(bad).digest()!=hashlib.sha384(owner).digest()
    m.verify()
    stock=m.validate()
    assert len(stock)==50 and sum(v[3]=='disabled' for v in stock)==4
    assert len(m.kept())==2 and m.WINDOW==12870<<20
    for change in (dict(base=m.FLOOR),dict(size=1),dict(base=m.DMA[1]['base'])):
        broken=copy.deepcopy(m.DMA)
        broken[0].update(change)
        try:m.validate(broken)
        except ValueError:continue
        raise AssertionError('unsafe arena accepted')
    try:m.firmware(m.DMA[0]['base']-m.MEM['payload']+4096)
    except ValueError:pass
    else:raise AssertionError('payload collision accepted')
    with tempfile.TemporaryDirectory() as tmp:
        soc=m.BOARD.parent/'UniXNU-sm8850-common/dts'
        if (soc/'sm8850.dtsi').exists() and shutil.which('dtc') and shutil.which('fdtget'):
            for variant in ('hes-daily-edge','hes-daily'):
                tree=Path(tmp)/(variant+'.dtb')
                subprocess.run(['dtc','-I','dts','-O','dtb','-i',soc,'-i',m.BOARD/'dts','-o',tree,m.BOARD/'dts'/(variant+'.dts')],check=True)
                def dt(opt,*args):
                    return subprocess.check_output(['fdtget',opt,tree,*args],text=True).strip()
                root='/reserved-memory'
                actual=[]
                for n in dt('-l',root).splitlines():
                    path=root+'/'+n
                    props=dt('-p',path).splitlines()
                    values=[int(v,16) for v in dt('-tx',path,'reg').split()]
                    a,b,c,d=values
                    addr=(a<<32)|b
                    disabled='status' in props and dt('-ts',path,'status')=='disabled'
                    assert disabled or 'no-map' in props
                    actual.append((addr,addr+(c<<32)+d,disabled))
                expect=[(a,b,t=='disabled') for a,b,n,t in stock]+[(a['base'],a['base']+a['size'],False) for a in m.DMA]
                assert sorted(actual)==sorted(expect)
                assert sum(n.startswith('cpu@') for n in dt('-l','/cpus').splitlines())==m.PROFILE['desktop']['cores']
                assert dt('-ts','/wlan','status')==dt('-ts','/bluetooth','status')=='okay'
    def make(env,digest='0'*96,trust='0'*64):
        spec=board.settings(env,'VerifiedRoot.OwnerBootSet.v1',digest,trust)
        assert tomllib.loads(board.dump(spec))==spec
        return spec
    for trace in ('0','1'):
        for large in ('0','1'):
            for edge in ('0','1'):
                e=create_profile()
                e.update(HES_HYGIENE_TRACE=trace,HES_VM16K=large,HES_EDGE=edge,HES_EDGE_INPUT=edge,HES_C4=edge)
                spec=make(e)
                args=spec['payload']['kernel_args']
                assert ('cs-lazy=1' in args)==(large=='0')
                assert ('armcpu-edge=1' in args)==(edge=='1')
                assert ('hes-irq-trace=1' in args)==(trace=='1')
                assert 'rd=md0' not in args and 'hes-data=2' not in args
                assert 'native-ufs-root=1' in args and 'vmm-hide=bluetoothd' in args
    if previous:
        old=tomllib.loads(previous.read_text())
        latest=make(create_profile(),old['adt']['chosen']['bytes']['boot-manifest-hash'],old['payload']['trust_cache_sha256'][0])
        assert latest['device_tree']['source']=='device:dts/hes-daily-edge.dts'
        for key in ('payload','adt','kernel','components','firmware'):
            assert latest[key]==old[key],(key,[n for n in latest[key] if latest[key][n]!=old[key].get(n)])
        print('Existing kernel arguments, memory geometry, trust binding, screen, and defaults reproduced')
    print('HES desktop profiles, GIC topology, fixed stock reservations, DMA areas and collision rejection OK')
if __name__=='__main__':
    ap=argparse.ArgumentParser()
    ap.add_argument('--compare',type=Path)
    check(ap.parse_args().compare)
