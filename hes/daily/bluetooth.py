"""HES macOS UART front end. Use the pinned *guest* daemon and QcaBluetooth.
Only route the controller, H4 shutdown and supported device capabilities.
Keep the daemon's original pairing key storage, entitlements and launchd jobs.
"""
import hashlib,json,os,plistlib,re,struct,subprocess,sys,tempfile,tomllib
from pathlib import Path
from contextlib import contextmanager

root=Path(__file__).resolve().parents[2]
source=root/'sheng/drivers/QcaBluetooth'
dest=Path(os.environ['HES_DAILY_WORK']).resolve(strict=True)/'bluetooth'
system=root/'private/d105-work'

@contextmanager
def guest():
    profile=tomllib.loads((root/'upstream/profiles/os/macos-27.3-26C5035r/profile.toml').read_text())
    e,=(v for v in json.loads((system/'layout.json').read_text())['entries'] if v['name']=='OS')
    assert e['sha256']==profile['root']['os_image_sha256']
    start,size=e['offset'],e['bytes']
    assert start>0 and size>0 and start%512==size%512==0
    with tempfile.TemporaryDirectory(dir=dest.parent) as m:
        mount=Path(m).resolve()
        parts=plistlib.loads(subprocess.check_output(['hdiutil','attach','-readonly','-nobrowse',
            '-noautoopen','-noautofsck','-imagekey','diskimage-class=CRawDiskImage','-section',
            f'{start//512},{size//512}','-mountpoint',mount,'-plist',system/'hes-system.shngroot']))['system-entities']
        device=next(p['dev-entry'] for p in parts if 'dev-entry' in p)
        try:
            assert os.path.ismount(mount)
            binary=(mount/'usr/sbin/bluetoothd').resolve(strict=True)
            assert binary.is_relative_to(mount) and binary.is_file()
            yield binary
        finally:subprocess.run(['hdiutil','detach',device],check=True)

def check_uart(data,daemon):
    """Check the UART enum in the pinned guest without altering either executable."""
    # Both ARM subtypes label the UART fallback in their transport selector.
    # Read the matching MOV W0 immediate, independently of our device tree.
    assert struct.unpack_from('>II',data)==(0xcafebabe,3)
    for i,sub in enumerate((0x80000002,0x8000000c)):
        cpu,kind,base,n,_=struct.unpack_from('>5I',data,28+i*20)
        assert (cpu,kind)==(0x0100000c,sub) and base+n<=len(data)
        def word(pc):
            assert 0<=pc<n-3 and pc%4==0
            return struct.unpack_from('<I',data,base+pc)[0]
        def branch(pc,link):
            op=word(pc)
            assert op>>26==(37 if link else 5)
            imm=op&0x3ffffff
            return pc+4*(imm-(1<<26) if imm&(1<<25) else imm)
        if daemon:
            load=(0x16e994,0x16b880)[i]
            label=b'FindTransportType -- UART Transport\n\0'
            result=load+8
        else:
            log=(0x28ebc,0x28568)[i]
            load=branch(log,True)+24
            label=b'BlueTool -- UART Transport\0'
            result=branch(log+4,False)
        page,add=word(load-4),word(load)
        assert page&0x9f000000==0x90000000 and add&0xffc00000==0x91000000
        assert (page&31)==((add>>5)&31)
        delta=((page>>5&0x7ffff)<<2)|(page>>29&3)
        address=((load-4)&~4095)+(delta<<12)+(add>>10&4095)
        assert data[base+address:base+address+len(label)]==label
        assert word(result)==(0x52800000|(3<<5))  # MOV W0, #3
        # BLTH following a service match and the board-ID fallback feed the
        # same UART type. An entry in the device tree alone cannot start the
        # controller if the system daemon chose its virtual platform path.
        blth=((0x16e784,0x16b670) if daemon else (0x28b84,0x28230))[i]
        branch_to_uart=word(blth+20)
        assert branch_to_uart&0xff00001f==0x35000000  # CBNZ W0
        uart=blth+20+((branch_to_uart>>5)&0x7ffff)*4
        assert word(uart+(4 if daemon else 0))==(0x52800060|(8 if daemon else 0))
        piece=data[base:base+n]
        assert b'transport-encoding\0' in piece and b'BLTH\0' in piece
        if daemon:
            assert b'kern.hv_vmm_present\0' in piece
            assert b'Bluetooth is running inside a Virtual Machine, so skipping chip initialization' in piece

def system_service():
    # The M6 replacements never reached the UART. Keep the system launchd
    # jobs, executables, signature requirements, key storage and libraries.
    with guest() as daemon:
        m=daemon.parents[2]
        # Check the preinstalled audio host while the OS is mounted read-only.
        import microphone
        if microphone.enabled():
            from microphone_hal import check_guest
            check_guest(m)
            sys.path.insert(0,str(root/'hes/scripts'))
            try:
                import hes_location
                if hes_location.enabled():hes_location.check_guest(m)
            finally:sys.path.pop(0)
        for exe,name,sha in (
            (daemon,'com.apple.bluetoothd','eb0d4a8566365f95df5b6bc42537cef2cc1cec785834e507a55df9930c0dd539'),
            (daemon.with_name('BlueTool'),'com.apple.BlueTool','0d9cbbaf05c1bb214f554f06f995dad6ba6f3df6d1a41785981e51bddbb59901')):
            data=exe.read_bytes()
            if exe.resolve()!=exe or hashlib.sha256(data).hexdigest()!=sha or b'/dev/cu.BLTH' not in data:
                raise ValueError('Unexpected guest Bluetooth service '+name)
            subprocess.run(['codesign','--verify','--strict',exe],check=True)
            check_uart(data,exe==daemon)
            job=plistlib.loads((m/'System/Library/LaunchDaemons'/(name+'.plist')).read_bytes())
            if job['Label']!=name or job['ProgramArguments'][0]!='/usr/sbin/'+exe.name or job.get('Disabled'):
                raise ValueError('Guest Bluetooth launch job '+name)
            if exe==daemon:
                if job.get('RunAtLoad')!=True or 'BT_HCI_TRANSPORT' in job.get('EnvironmentVariables',{}):
                    raise ValueError('Guest Bluetooth startup or transport conflict')
                if not all(k in data for k in (b'BT_HCI_TRANSPORT\0',b'H4BC\0',b'POSIX\0')):
                    raise ValueError('Guest system UART selector')
                if os.getenv('HES_BT_STOCK_REPLAY')=='1':
                    subprocess.run([os.getenv('HES_UNICORN_PYTHON','/usr/bin/python3'),'-B',
                                    root/'hes/tests/bt-stock-transport.py',exe],check=True)
    print('Verified HES system bluetoothd, BlueTool, both ARM UART selectors (3), launchd jobs and cu.BLTH')

def build():
    if os.getenv('HES_REUSE_M6')=='1':
        return system_service()
    os.environ.pop('CCC_OVERRIDE_OPTIONS',None)
    sys.path.insert(0,str(source/'tools'))
    builder=source/'tools/build-userland.py'
    code=builder.read_text()
    assert code.count('.volatile_root_keys()')==1
    code=code.replace('.volatile_root_keys()','')
    with guest() as binary:
        sys.argv=[str(builder),str(dest),'--bluetoothd',str(binary),'--os','macos27','--pagesize','4096']
        exec(compile(code,str(builder),'exec'),dict(__file__=str(builder),__name__='__main__'))
    # BlueTool is a regular launchd job on this macOS image. Do not use
    # the iOS no-container entitlement supplied by the shared builder.
    tool=dest/'bin/BlueTool'
    subprocess.run(['codesign','--force','--sign','-','--pagesize','4096','--identifier',
                    'org.unixnu.bluetooth.BlueTool',tool],check=True)
    report=json.loads((dest/'report.json').read_text())
    assert report['native_entitlements_preserved'] and not report['launchd_job_overrides']
    assert report['patch']['adapter_ready'] and report['native_input_sha256']=='82e244d5dcafbc150e820416ac7037debc9def106eae043ee51ed4e2c84e7721'
    marker={'native_input_sha256':report['native_input_sha256'],'files':{}}
    for name in ('bin/BlueTool','bin/bluetoothd','lib/QcaBTType0.dylib'):
        f=dest/name
        subprocess.run(['codesign','--verify','--strict',f],check=True)
        detail=subprocess.run(['codesign','-dvvv',f],capture_output=True,text=True,check=True)
        file_hash=hashlib.sha256(f.read_bytes()).hexdigest()
        cd=re.search('^CDHash=([a-f0-9]{40})$',detail.stderr,re.M)[1]
        if f==tool:
            ent=subprocess.run(['codesign','-d','--entitlements',':-',f],check=True,capture_output=True)
            assert not ent.stdout or not plistlib.loads(ent.stdout)
            report['files'][name].update(cdhash=cd,sha256=file_hash)
        assert report['files'][name]['cdhash']==cd and report['files'][name]['sha256']==file_hash
        marker['files'][name]=file_hash
    (dest/'bin/QcaBluetooth.runtime').write_text(json.dumps(marker,sort_keys=True)+'\n')
    (dest/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    print('Verified 26C5035r Bluetooth UART adapter, system launch jobs and unchanged daemon entitlements')

if __name__=='__main__':build()
