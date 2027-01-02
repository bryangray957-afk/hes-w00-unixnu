"""Assemble and verify the HES-W00 daily hardware package for the guest Data volume."""
import hashlib,json,os,struct,subprocess,plistlib,runpy,tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
# Local test build only. A fixed, silent AVC frame counter, no user media.
AVC_BYTES=3113459
AVC_SHA='d0f54f824c680be70be1caecd4230dba5b89cc989918b3f1330306f217d38d63'
AVC_HEAD=b'\0\0\0\x1cftypmp42\0\0\0\1isommp41mp42'

def avc_fixture():
    name=os.getenv('HES_AVC_FIXTURE')
    if not name:return None
    path=Path(name)
    if not (os.getenv('HES_VIDEO_BOOT')=='1' and os.getenv('HES_UFS_DATA')!='1'
            and path.is_file() and path.stat().st_size==AVC_BYTES):
        raise ValueError('AVC fixture requires the temporary Data video test profile and exact sample')
    data=path.read_bytes()
    if not data.startswith(AVC_HEAD) or hashlib.sha256(data).hexdigest()!=AVC_SHA:
        raise ValueError('AVC fixture does not match the offline counter')
    return data

def verify_avc_fixture(shim):
    pos=shim.find(AVC_HEAD)
    named='离线播放测试.mp4'.encode()+b'\0' in shim
    if pos<0 and not named and not os.getenv('HES_AVC_FIXTURE'):return
    assert named and pos>=0 and shim.count(AVC_HEAD)==1
    assert os.getenv('HES_UFS_DATA')!='1' and os.getenv('HES_VIDEO_BOOT')=='1'
    assert hashlib.sha256(shim[pos:pos+AVC_BYTES]).hexdigest()==AVC_SHA
    print('HES temporary desktop AVC chart 1920x1080, 450 frames, exact MP4 verified')

STOCK=ROOT/'private/hes-android/stock-117'
FW=Path('private/var/firmware')
HAL=Path('Library/Audio/Plug-Ins/HAL/ShengAudio.driver')
MAIN=HAL/'Contents/MacOS/ShengAudio'
PANEL=Path('Users/hes/Desktop/平板控制.app')
PANEL_BIN=PANEL/'Contents/MacOS/HesControls'
DAEMON=Path('Library/LaunchDaemons/org.unixnu.wifi.supplicant.plist')
WIFI=Path('private/var/hes-wifi')
CLIENT=WIFI/'bin/unixnu-wpa_supplicant'
CONFIG=WIFI/'etc/wifi/wpa_supplicant.conf'
JOIN=FW/'kiwi/hes-join.bin'
# Only legacy builds overlay these directories. M6 leaves the OS versions in place.
BT=Path('private/var/ngpu')
BT_EXES={BT/'sbin/BlueTool':'bin/BlueTool',BT/'sbin/bluetoothd':'bin/bluetoothd',
         BT/'lib/QcaBTType0.dylib':'lib/QcaBTType0.dylib'}
BT_STAMP=BT/'sbin/QcaBluetooth.runtime'
def personal():
    return runpy.run_path(str(ROOT/'hes/daily/network.py'))['read_private'](work())
def additional():
    if os.getenv('HES_WIFI_PERSONAL')!='1':return b''
    extra=runpy.run_path(str(ROOT/'hes/daily/network.py'))['saved']()
    return extra if extra and extra!=personal() else b''
def boot_network():
    # M6 is already deployed and its digest is part of the storage ABI.
    # Carry only the additional record in the private boot descriptor.
    return additional() if os.getenv('HES_REUSE_M6')=='1' else b''
def work():
    p=Path(os.environ['HES_DAILY_WORK']).resolve(strict=True)
    assert p.is_dir() and p.is_absolute()
    return p

def code_hash(folder,path):
    bundle=work()/folder/path
    subprocess.run(['codesign','--verify','--strict',bundle],check=True)
    if folder=='bluetooth':
        report=json.loads((work()/folder/'report.json').read_text())
        entry=report['files'][path]
        assert hashlib.sha256(bundle.read_bytes()).hexdigest()==entry['sha256']
        h=entry['cdhash']
    else:h=json.loads((work()/folder/'trust.json').read_text())['cdhash']
    assert len(bytes.fromhex(h))==20 and h==h.lower()
    info=subprocess.run(['codesign','-dvvvv',bundle],capture_output=True,text=True,check=True)
    assert ('CDHash='+h) in info.stderr.splitlines() and 'Page size=4096' in info.stderr.splitlines()
    return h

def code_hashes():
    hashes=[code_hash('hal',HAL.name),
            code_hash('supplicant','bin/'+CLIENT.name)]
    stock=os.getenv('HES_REUSE_M6')=='1'
    if not stock:
        hashes.extend(code_hash('bluetooth',src) for src in BT_EXES.values())
    assert len(set(hashes))==(2 if stock else 5)
    return hashes

def mic_enabled():
    return runpy.run_path(str(ROOT/'hes/daily/microphone.py'))['enabled']()
def audio_addons():
    for workdir,source in (('mic','microphone_hal.py'),('dpa','display_audio.py')):
        yield workdir,runpy.run_path(str(ROOT/'hes/daily'/source))

def audio_count():
    return 2 if mic_enabled() else 0

def verify_audio(folder,hashes):
    inside=[]
    for sub,tools in audio_addons():
        rel=tools['prefix']
        if not mic_enabled():
            assert not (folder/rel).exists()
            continue
        code=code_hash(sub,rel.name)
        tools['verify_bundle'](folder,work()/sub/rel.name,hashes,code)
        inside.append(code)
    assert len(set(inside))==audio_count() and not set(inside).intersection(code_hashes())

def bulk_enabled():
    return all(os.getenv(k)=='1' for k in ('HES_REUSE_M6','HES_BALDUR_DESKTOP','HES_ROOT_STAGE'))

def tools_count():
    return sum(1 for _ in user_tools()) if bulk_enabled() else 0

def user_tools():
    yield ('fbmenu','hes-fbmenu',ROOT/'hes/daily/HesBootMenu.m',
           ['-std=gnu17','-fobjc-arc','-framework','AppKit'],b'kern.hes_menu_destination')
    if os.getenv('HES_DFPS')=='1':
        yield ('refresh','hes-refresh',ROOT/'hes/daily/HesRefreshPanel.m',
               ['-std=gnu17','-fobjc-arc','-Wno-unused-parameter','-framework','AppKit','-framework','IOKit'],b'HesBacklight')
    yield ('usbcli','hes-usb',Path(__file__).with_name('hes-usb.c'),
           ['-std=gnu17','-DHES_USB_GUEST','-DHES_USB_WINDOW','-lz','-fobjc-arc',
            '-Wno-unused-parameter',Path(__file__).with_name('hes-usb-window.m'),'-framework','AppKit','-framework','IOKit'],
           b'/dev/hesbulk')
    yield ('lighting','hes-rgb',ROOT/'hes/daily/HesLighting.m',
           ['-std=gnu17','-fobjc-arc','-Wno-unused-parameter','-framework','AppKit','-framework','IOKit'],b'/dev/hesrgb')
    yield ('device','hes-device',ROOT/'hes/daily/HesDevicePanel.m',
           ['-std=gnu17','-fobjc-arc','-Wno-unused-parameter','-framework','AppKit','-framework','IOKit',
            '-framework','CoreLocation','-Wl,-sectcreate,__TEXT,__info_plist,'+str(ROOT/'hes/daily/Device-Info.plist')],
           b'HESMotionCounts')
    yield ('btpanel','hes-bluetooth',ROOT/'hes/daily/HesBluetoothPanel.m',
           ['-std=gnu17','-fobjc-arc','-Wno-unused-parameter','-framework','AppKit','-framework','IOKit',
            '-framework','IOBluetooth','-framework','IOBluetoothUI','-framework','CoreBluetooth',
            '-Wl,-sectcreate,__TEXT,__info_plist,'+str(ROOT/'hes/daily/Bluetooth-Info.plist')],b'HesBacklight')

def compile_tool(src,args,tool):
    subprocess.run(['xcrun','--sdk','macosx','clang','-target','arm64e-apple-macos27.0',
                        '-O2','-Wall','-Wextra','-Werror',src,*args,'-o',tool],check=True)

def build_tools(target):
    if not bulk_enabled():return
    import shutil
    for sub,toolname,src,args,_ in user_tools():
        where=work()/sub
        where.mkdir(exist_ok=True)
        tool=where/toolname
        if sub=='usbcli':
            import hes_usb_pair
            # Kept in the private, disposable job directory. Never put key
            # bytes in a compiler argument, log, manifest or public source.
            with tempfile.TemporaryDirectory(dir=where) as td:
                header=Path(td)/'pair.h'
                hes_usb_pair.header(header,create=True)
                compile_tool(src,[*args,'-include',header],tool)
        else:compile_tool(src,args,tool)
        subprocess.run(['codesign','--force','--sign','-','--pagesize','4096',
                        *(['--options','runtime'] if sub=='fbmenu' else []),
                        '--identifier','org.unixnu.'+tool.name,tool],check=True)
        info=subprocess.run(['codesign','-dvvvv',tool],capture_output=True,text=True,check=True)
        h,=[x.removeprefix('CDHash=') for x in info.stderr.splitlines() if x.startswith('CDHash=')]
        (where/'trust.json').write_text(json.dumps({'cdhash':h})+'\n')
        assert code_hash(sub,tool.name)==h
        shutil.copyfile(tool,target/tool.name)
        (target/tool.name).chmod(0o755)

def verify_tools(folder,hashes):
    inside=[]
    for sub,toolname,_,_,device in user_tools():
        path=folder/'bin'/toolname
        if not bulk_enabled():
            assert not path.exists()
            continue
        assert path.is_file() and not path.is_symlink() and os.access(path,os.X_OK)
        # addon_hashes restores the on-image mode. XNU creates these files
        # as root. The reboot gate also validates the live vnode and owner.
        assert path.stat().st_mode & 0o7777 == 0o755,toolname
        raw=path.read_bytes()
        assert device+b'\0' in raw and b'HES_TEST_FD' not in raw
        imports=subprocess.check_output(['xcrun','nm','-u',path],text=True).splitlines()
        io={line.strip() for line in imports if line.strip().startswith(('_IO','_kIO'))}
        if sub=='fbmenu':
            flags=subprocess.run(['codesign','-dvvvv',path],check=True,capture_output=True,text=True).stderr
            assert 'runtime' in flags and '_sysctlbyname' in imports and not io
            assert '_system' not in imports and '_reboot' not in imports
        elif sub=='usbcli':
            import hes_usb_pair
            assert hes_usb_pair.pairing(path=hes_usb_pair.KEY) in raw
            assert '_CCHmac' in imports and '_timingsafe_bcmp' in imports
            assert b'--window\0' in raw and b'HES_USB_PROGRESS' in raw
            assert b'HES_USB_AUTOTYPE\0' in raw and b'HES_TYPE ' in raw
            assert b'HesBacklight\0' in raw and b'HESConnectorInfo\0' in raw
            # Read the connector snapshot. No USB host plugins or clients.
            assert io=={'_IOObjectRelease','_IORegistryEntryCreateCFProperty','_IOServiceGetMatchingService',
                        '_IOServiceMatching','_kIOMainPortDefault'},io
        elif sub=='refresh':
            assert all(x in raw for x in (b'HESRefreshMode',b'HESRefreshKeep',b'HESRefreshStatus'))
            assert io=={'_IOObjectRelease','_IORegistryEntryCreateCFProperty','_IORegistryEntrySetCFProperty',
                        '_IOServiceGetMatchingService','_IOServiceMatching','_kIOMainPortDefault'},io
        elif sub=='device':
            assert all(k in raw for k in (b'NSLocationWhenInUseUsageDescription',b'NSLocationUsageDescription',
                b'org.unixnu.hes-device',b'requestLocation',b'requestWhenInUseAuthorization',b'IOPlatformSerialNumber',
                b'HESMotionTest',b'hw.model',b'machdep.cpu.brand_string',b'product-name',
                b'hes-display-model',b'hes-unit-serial',b'IODeviceTree:/chosen'))
            assert '_OBJC_CLASS_$_CLLocationManager' in imports
            assert all(k not in imports for k in ('_NSLog','_fopen','_write','_connect','_send','_system'))
            assert io=={'_IOObjectRelease','_IORegistryEntryCreateCFProperty','_IORegistryEntrySetCFProperty',
                        '_IOServiceGetMatchingService','_IOServiceMatching','_kIOMainPortDefault','_IORegistryEntryFromPath'},io
        elif sub=='btpanel':
            assert all(k in raw for k in (b'NSBluetoothAlwaysUsageDescription',b'org.unixnu.hes-bluetooth',
                b'IOBluetoothPreferenceSetControllerPowerState',b'IOBluetoothPreferenceGetControllerPowerState',
                b'IOBluetoothDeviceInquiry',b'deviceInquiryDeviceNameUpdated:device:devicesRemaining:',
                b'CBCentralManager',b'IOBluetoothPairingController',b'HONOR WIN Pad Touch',b'HESBluetoothDiscovery'))
            assert b'/dev/cu.BLTH' not in raw and b'/dev/tty.BLTH' not in raw
            assert io=={'_IOObjectRelease','_IORegistryEntryCreateCFProperty','_IOServiceGetMatchingService',
                        '_IOServiceGetMatchingServices','_IOIteratorNext','_IOServiceMatching','_kIOMainPortDefault',
                        '_IORegistryEntrySetCFProperty'},io
        else:
            assert b'HesHapticHID\0' in raw
            assert io=={'_IOHIDDeviceClose','_IOHIDDeviceCreate','_IOHIDDeviceOpen','_IOHIDDeviceSetReport',
                        '_IOIteratorIsValid','_IOIteratorNext','_IOObjectRelease','_IORegistryEntryCreateCFProperties',
                        '_IOServiceGetMatchingServices','_IOServiceMatching','_kIOMainPortDefault'},io
        assert raw==(work()/sub/toolname).read_bytes()
        subprocess.run(['codesign','--verify','--strict',path],check=True)
        h=code_hash(sub,toolname)
        assert list(hashes).count(h)==1 and h not in code_hashes()
        inside.append(h)
    assert len(set(inside))==tools_count()
    if inside:print('HES USB transfer and six-zone RGB panel, targets and trust verified')
    if inside:print('HES connector snapshot and manual HES haptic controller verified')
    if inside:print('HES system Bluetooth discovery, touch guard and standard pairing assistant linked')

def verify_native_ui(folder):
    assert not (folder/'Library/LaunchAgents/local.hes.status.plist').exists()
    assert not (folder/'Library/Application Support/HES/HesStatus').exists()
    assert not (folder/PANEL).exists()
    shim=(folder/'bootshim/apfs_boot_util').read_bytes()
    verify_avc_fixture(shim)
    import hes_location
    hes_location.verify_shim(shim)
    assert (b'/System/Volumes/Data/Users/hes/Desktop' in shim)==(os.getenv('HES_REUSE_M6')=='1')
    if os.getenv('HES_REUSE_M6')=='1':
        from hes_large_seed import menu_plist
        assert menu_plist() in shim and hashlib.sha256(menu_plist(True)).hexdigest().encode() in shim
        assert b'/System/Volumes/Data/private/etc\0' in shim
        if os.getenv('HES_ROOT_STAGE')=='1' and os.getenv('HES_IDLE_POWER')=='1':
            reader=Path(__file__).with_name('guest-power.command').read_bytes()
            assert reader in shim and '电量与功率.command'.encode()+b'\0' in shim
        assert b'/var/db/timezone/zoneinfo/Asia/Shanghai\0' in shim
        assert code_hash('controls',PANEL.name) not in code_hashes()
        for f in (work()/'controls'/PANEL.name).rglob('*'):
            if f.is_file():assert hashlib.sha256(f.read_bytes()).hexdigest().encode() in shim
    if bulk_enabled() and os.getenv('HES_IDLE_POWER')=='1' and os.getenv('HES_UFS_DATA')!='1':
        transfer=Path(__file__).with_name('guest-transfer.command').read_bytes()
        assert transfer in shim and 'USB 文件传输.command'.encode()+b'\0' in shim
        bluetooth=Path(__file__).with_name('guest-bluetooth.command').read_bytes()
        assert bluetooth in shim and '蓝牙状态.command'.encode()+b'\0' in shim
        if os.getenv('HES_DFPS')=='1':
            refresh=Path(__file__).with_name('guest-refresh.command').read_bytes()
            assert refresh in shim and '刷新率.command'.encode()+b'\0' in shim
        device=Path(__file__).with_name('guest-device.command').read_bytes()
        assert device in shim and '本机与定位.command'.encode()+b'\0' in shim
        devices=Path(__file__).with_name('guest-devices.command').read_bytes()
        assert devices in shim and '蓝牙设备.command'.encode()+b'\0' in shim
        lighting=Path(__file__).with_name('guest-lighting.command').read_bytes()
        assert lighting in shim and '灯效控制.command'.encode()+b'\0' in shim
    print('Native macOS controls with no legacy status agent or control panel')

def merged(name,fetch):
    # QcomMdt.c qcom_mdt_split_read, gathered on the host. Keep ALL bytes,
    # including signed metadata, at the original ELF program header offsets.
    h=fetch(name+'.b00')
    assert h[:6]==b'\x7fELF\x01\x01' and len(h)>=52
    off=struct.unpack_from('<I',h,28)[0]
    step,n=struct.unpack_from('<HH',h,42)
    assert step==32 and 2<=n<=64 and off+n*step<=len(h)
    segs=[struct.unpack_from('<I8xI',h,off+i*step+4) for i in range(n)]
    assert segs[0]==(0,len(h))
    end=0
    for pos,size in sorted(segs):
        if size:
            assert end<=pos and pos+size<=0x6000000
            end=pos+size
    image=bytearray(end)
    for i,(pos,size) in enumerate(segs):
        if size:
            data=fetch(f'{name}.b{i:02d}')
            assert len(data)==size,(name,i,len(data),size)
            image[pos:pos+size]=data
    return bytes(image)

def files():
    sums={n:h for h,n in (s.split('  ',1) for s in (STOCK/'firmware.sha256').read_text().splitlines())}
    def fetch(n):
        b=(STOCK/'tree'/n).read_bytes()
        if hashlib.sha256(b).hexdigest()!=sums[n]:raise ValueError('HES firmware drift '+n)
        return b
    def image(n):return fetch('vendor/firmware_mnt/image/'+n)
    blobs={FW/'audio'/(n+'.mbn'):merged(n,image) for n in ('adsp','adsp_dtb')}
    for n in ('amss20.bin','phy_ucode20.elf','hes_w00_bdwlan.elf','hes_regdb.bin','qdss_trace_config_v1.cfg'):
        blobs[FW/'kiwi'/n]=image('kiwi/'+n)
    for n in ('hmtbtfw20.tlv','hmtnv20.b2e'):
        blobs[FW/'bt'/n]=fetch('vendor/bt_firmware/image/'+n)
    if os.getenv('HES_VIDEO')=='1' and os.getenv('HES_VIDEO_BOOT')!='1':
        # Iris VPU 4.0 firmware (PAS ID 9). Only a freshly built Data seed
        # receives it; --reuse-m6 keeps the pinned M6 bytes unchanged.
        blobs[FW/'vpu40_2v.mbn']=fetch('vendor/firmware/vpu40_2v.mbn')
    nvm=FW/'bt/hmtnv20.b2e'
    blobs[nvm]=runpy.run_path(str(ROOT/'hes/daily/identity.py'))['nvm'](work(),blobs[nvm])
    # FS192x init and MUSIC are checked and compiled via daily/speakers.py.
    code_hashes()
    bundles=[('hal',HAL,MAIN)]
    if os.getenv('HES_REUSE_M6')=='1':bundles.append(('controls',PANEL,PANEL_BIN))
    for folder,base,exe in bundles:
        bundle=work()/folder/base.name
        for rel in ('Contents/Info.plist','Contents/MacOS/'+exe.name,'Contents/_CodeSignature/CodeResources'):
            assert not (bundle/rel).is_symlink()
            blobs[base/rel]=(bundle/rel).read_bytes()
    if os.getenv('HES_REUSE_M6')!='1':
        bt=work()/'bluetooth'
        blobs[BT_STAMP]=(bt/'bin'/BT_STAMP.name).read_bytes()
        marker=json.loads(blobs[BT_STAMP])
        assert marker['native_input_sha256']=='82e244d5dcafbc150e820416ac7037debc9def106eae043ee51ed4e2c84e7721'
        for dst,src in BT_EXES.items():
            blobs[dst]=(bt/src).read_bytes()
            assert hashlib.sha256(blobs[dst]).hexdigest()==marker['files'][src]
    ctl=work()/'supplicant'
    blobs[CLIENT]=(ctl/'bin'/CLIENT.name).read_bytes()
    blobs[CONFIG]=(ctl/'etc/wifi'/CONFIG.name).read_bytes()
    blobs[DAEMON]=(ctl/'daemons'/DAEMON.name).read_bytes()
    assert blobs[CONFIG].splitlines()[-1]==b'ap_scan=1' and b'network=' not in blobs[CONFIG]
    job=plistlib.loads(blobs[DAEMON])
    assert job['Label']==DAEMON.stem and job['RunAtLoad'] and job['KeepAlive'] and job['UserName']=='root'
    assert job['ProgramArguments']==['/'+str(CLIENT),'-Dsheng','-ien0','-c/'+str(CONFIG),'-q','-s']
    profile=personal()
    if profile:
        blobs[JOIN]=profile if os.getenv('HES_REUSE_M6')=='1' else profile+additional()
    if os.getenv('HES_EXTERNAL_ADSP')=='1':
        assert os.getenv('HES_ALB_DAILY')=='1'
        out=work()/'external-adsp'
        out.mkdir(exist_ok=True)
        for name in ('adsp.mbn','adsp_dtb.mbn'):
            data=blobs.pop(FW/'audio'/name)
            dest=out/name
            if dest.exists():assert dest.read_bytes()==data
            else:dest.write_bytes(data)
    return blobs

def mode(rel):
    assert any(rel.is_relative_to(p) for p in (FW,HAL,PANEL)) or rel in (DAEMON,CONFIG,CLIENT,BT_STAMP,*BT_EXES)
    if rel==JOIN:return 0o600
    return 0o755 if rel in (MAIN,PANEL_BIN,CLIENT,*BT_EXES) else 0o644

def install(m,track,blobs):
    for rel,data in blobs.items():
        assert type(data) is bytes and data and '..' not in rel.parts
        p=m
        for name in rel.parent.parts:
            p/=name
            assert p.resolve()==p and p.is_relative_to(m)
            if not p.exists():
                p.mkdir();track(p,0o755)
            assert p.is_dir()
        p=m/rel
        assert p.resolve()==p and p.is_relative_to(m)
        with p.open('xb') as fh:fh.write(data)
        track(p,mode(rel))

def verify(m,blobs):
    for rel,data in blobs.items():
        p=m/rel
        assert p.resolve()==p and p.is_file() and p.stat().st_size==len(data),rel
        if rel!=JOIN:assert p.read_bytes()==data,rel
        st=p.stat()
        assert (st.st_uid,st.st_gid,st.st_mode&0o777,st.st_nlink)==(0,0,mode(rel),1),rel
    assert (m/JOIN).exists()==(JOIN in blobs)
    assert (m/PANEL).exists()==(PANEL_BIN in blobs)
    stock=os.getenv('HES_REUSE_M6')=='1'
    if stock:
        # Keep the pinned external volume byte-identical. Fail closed if a
        # future seed uses either directory for anything besides Bluetooth.
        assert not ({BT_STAMP,*BT_EXES} & set(blobs))
        for folder in (BT/'lib',BT/'sbin'):
            d=m/folder
            assert d.is_dir() and d.resolve()==d
            assert {p.name for p in d.iterdir()}=={p.name for p in (BT_STAMP,*BT_EXES) if p.parent==folder}
        manifest=json.loads((m/BT_STAMP).read_text())
        for rel,key in BT_EXES.items():
            data=m/rel
            assert data.is_file() and data.resolve()==data
            assert hashlib.sha256(data.read_bytes()).hexdigest()==manifest['files'][key]
    for item in (HAL,CLIENT,*BT_EXES,*([PANEL] if PANEL_BIN in blobs else [])):
        subprocess.run(['codesign','--verify','--strict',m/item],check=True)
    if os.getenv('HES_EXTERNAL_ADSP')=='1':
        assert not (m/FW/'audio').exists()
    print('Verified HES .117', 'external ADSP/DTB,' if os.getenv('HES_EXTERNAL_ADSP')=='1' else 'embedded ADSP/DTB,', 'KIWI, Hamilton, CoreAudio HAL, Wi-Fi and', 'system Bluetooth' if stock else 'Bluetooth adapter',
          len(blobs),'files, private network:',int(JOIN in blobs))
