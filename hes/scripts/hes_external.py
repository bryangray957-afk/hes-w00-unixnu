"""Build a private Data sidecar and a small DBR descriptor. No device I/O."""
import hashlib,os,struct
from pathlib import Path
OFFSET=20<<30
LIMIT=128<<20
M6=Path(os.environ.get('HES_M6_SEED',Path(__file__).resolve().parents[2]/'private/ufs-active.M6sKO1/external/hes-data.bin'))
M6_SUM='748b039316d268dfb1a8b31d66445881c5bfbdfe4f86a4363cec44580a14f961'
def reuse_m6(target):
    """Use the exact deployed seed, including its original APFS metadata."""
    if M6.is_symlink() or not M6.is_file() or M6.stat().st_mode&0o077:
        raise ValueError('private M6 seed required')
    raw=M6.read_bytes()
    if len(raw)!=62717952 or hashlib.sha256(raw).hexdigest()!=M6_SUM:
        raise ValueError('M6 deployed seed digest mismatch')
    data=raw[:62715104]
    if any(raw[len(data):]):raise ValueError('M6 padding')
    descriptor(data)
    for p,b in ((target,data),(target.with_suffix('.sha256'),(hashlib.sha256(data).hexdigest()+'\n').encode())):
        if p.is_symlink():raise ValueError('unexpected seed link')
        if p.exists():
            if p.read_bytes()!=b:raise ValueError('conflicting work seed')
        else:
            with p.open('xb') as f:f.write(b)
def reuse_m6_client(work):
    """The client's CDHash varies with the build path. Match the deployed binary."""
    import runpy,subprocess,tempfile
    from hes_daily import CLIENT
    from hes_symbol_seed import OPTIONS
    seed=work/'data-hes-daily.dbr'
    reuse_m6(seed)
    h=runpy.run_path(str(Path(__file__).with_name('prepare-od16.py')))
    with tempfile.TemporaryDirectory(dir=work) as tmp:
        raw=Path(tmp)/'verify.raw'
        h['expand'](seed,raw)
        with h['mount'](raw,OPTIONS+['on','-readonly']) as m:
            src=m/CLIENT
            if src.resolve()!=src or not src.is_file():raise ValueError('M6 client path')
            data=src.read_bytes()
            if hashlib.sha256(data).hexdigest()!='50f7191b62d239158f3e3389ef85f9384e10d29250d94872f14c696e79010381':
                raise ValueError('M6 client changed')
            subprocess.run(['codesign','--verify','--strict',src],check=True)
            info=subprocess.run(['codesign','-dvvvv',src],capture_output=True,text=True,check=True)
            cdhash='d32c6d03e86b7807d0a936d012fe6c7df76f372d'
            if 'CDHash='+cdhash not in info.stderr.splitlines():raise ValueError('M6 client identity')
    exe=work/'supplicant/bin'/CLIENT.name
    if exe.resolve()!=exe or not exe.is_file():raise ValueError('client build missing')
    exe.write_bytes(data)
    return cdhash

def descriptor(data,extra=b''):
    if not 4096<=len(data)<=LIMIT or struct.unpack_from('<8sIIQ',data)!= (b'DBRDISK1',1,4096,1<<34):
        raise ValueError('invalid HES Data seed')
    buf=bytearray(4144)
    struct.pack_into('<8sIIQQQQ8sQQ32s',buf,0,b'DBRDISK1',1,4096,1<<34,1,0,4096,
                     b'HESEXT01',OFFSET,len(data),hashlib.sha256(data).digest())
    if extra:
        import runpy
        valid=runpy.run_path(str(Path(__file__).resolve().parents[1]/'daily/network.py'))['valid']
        if not valid(extra):
            raise ValueError('invalid private HES boot profile')
        buf[104:205]=extra
        buf[205:237]=hashlib.sha256(extra).digest()
    return buf
def stage(work):
    import hes_daily
    data=(work/'data-hes-daily.dbr').read_bytes()
    stub=descriptor(data,hes_daily.boot_network())
    for name,b in [('external.dbr',stub),('external.sha256',(hashlib.sha256(stub).hexdigest()+'\n').encode()),
                   ('hes-data.bin',data+bytes(-len(data)%4096))]:
        path=work/name
        if path.exists():assert path.read_bytes()==b
        else:
            with path.open('xb') as f:f.write(b)
def verify(path,stub,*,expected_network=None):
    raw=path.read_bytes()
    if len(stub)!=4144:raise ValueError('invalid external descriptor length')
    extra=bytes(stub[104:205]) if any(stub[104:]) else b''
    if expected_network is not None and extra!=expected_network:
        raise ValueError('unexpected private profile in HES boot descriptor')
    external_video = os.getenv('HES_VIDEO')=='1' and os.getenv('HES_VIDEO_BOOT')!='1'
    if extra and hashlib.sha256(raw).hexdigest()!=M6_SUM and not external_video:
        raise ValueError('private boot profile requires the original M6 seed')
    n=struct.unpack_from('<Q',stub,64)[0]
    if len(raw)!=((n+4095)&~4095) or any(raw[n:]) or descriptor(raw[:n],extra)!=stub:
        raise ValueError('external HES Data mismatch')
    return raw[:n]

def boot_image(release):
    """Only the two HES scheduler profiles share the small Data ABI."""
    names=[release/f'HES-E9-4K-OD-{profile}-HWSCHED-Render-boot_a.img' for profile in ('SMP','EDGE')]
    matches=[p for p in names if p.is_file() and not p.is_symlink()]
    if len(matches)!=1:raise ValueError('expected exactly one HES boot image')
    return matches[0]

def audit(candidate, *, current=False, read_kernel=False, expected_srgb=None):
    """Match boot and Data. Optionally return the verified default kernel for replay."""
    from pathlib import Path
    import tempfile,subprocess,hes_lzma
    release=candidate/'release'
    image=boot_image(release)
    side=candidate/'external/hes-data.bin'
    for path in (image,side):
        if path.is_symlink() or path.stat().st_mode&0o077:
            raise ValueError('private regular files required')
        digest=hashlib.sha256(path.read_bytes()).hexdigest()
        if digest+'  '+path.name not in (path.parent/'SHA256SUMS').read_text().splitlines():
            raise ValueError('file digest mismatch')
    boot=image.read_bytes()
    if len(boot)!=0x102000+(38<<20) or boot[:8]!=b'ANDROID!':
        raise ValueError('unexpected boot layout')
    with tempfile.TemporaryDirectory(dir=candidate) as tmp:
        tmp=Path(tmp)
        (tmp/'packed').write_bytes(boot[0x102000:])
        hes_lzma.decode(tmp/'packed',tmp/'fat')
        stub=subprocess.check_output(['mtype','-i',tmp/'fat','::EFI/UniXNU/Payloads/scratch-data.img'])
        data=verify(side,stub)
        print('Verified paired boot and Data:',len(boot),side.stat().st_size,'seed bytes:',len(data))
        def payload(name):
            return subprocess.check_output(['mtype','-i',tmp/'fat','::EFI/UniXNU/Payloads/'+name])
        if current or read_kernel:
            import tomllib
            config=tomllib.loads(subprocess.check_output(
                ['mtype','-i',tmp/'fat','::EFI/UniXNU/unixnu.toml']).decode())
            default,=[entry for entry in config['entry'] if entry['id']==config['boot']['default']]
            if default['path']!='Payloads/kernel.macho':
                raise ValueError('unexpected HES default entry')
            kernel=payload('kernel.macho')
        if current:
            from hes_persona_adt import parse
            from hes_screen import BALDUR_BGRA, check, product_colors
            tree=parse(payload('kernel.macho.adt'))
            bgra=BALDUR_BGRA.encode() in tree.get(('chosen',),{}).get('text-fixups',b'').split(b'\0')
            srgb=product_colors(tree)
            if expected_srgb is not None and srgb!=expected_srgb:
                raise ValueError('wrong packed HES product color profile')
            check(tree,outline=True,menu_edges=True,bgra=bgra,srgb=srgb)
            if bgra and b'MARK DPU METAL8 ' not in kernel:
                raise ValueError('BGRA display profile without HES native BGRA support')
            edge='-EDGE-' in image.name
            if current:
                import hes_hygiene
                hes_hygiene.verify_tree(default['args'].split(),tree,edge,hes_hygiene.tracing())
            if (b'MARK DAILY EDGE ' in kernel)!=edge:
                raise ValueError('unexpected HES CPU profile')
            if edge:
                for i in range(8):
                    row,=[v for k,v in tree.items() if k and k[-1]==f'cpu{i}']
                    if row['cluster-type']!=struct.pack('<I',ord('E' if i<6 else 'P')):
                        raise ValueError('unexpected CPU affinity')
                if not current:
                    # Read-only audit also accepts legacy EDGE images that
                    # carried an inactive DT trace key paired with an IRQ flag.
                    legacy='hes-irq-trace=1' in default['args'].split()
                    if tree['defaults',].get('hes-preempt-trace')!=(struct.pack('<I',1) if legacy else None):
                        raise ValueError('inconsistent packed preemption telemetry')
            for required in (b'MARK DAILY RATE',b'HESRxKbps',b'HESTxKbps',b'HESAudio',b'HESWiFiSession',
                             b'avs/audio',b'charger/charger',
                             b'MARK DPU PACE ',b'MARK DPU FLOW ',b'MARK DPU PIPE ',
                             b'MARK HIDSYNC ',b'MARK DAILY WLANUI ',b'MARK DAILY SCAN ',b'MARK UFS TAIL n=',
                             b'MARK WSFAULT pid=%d code=%llx sig=%d vm=',b'MARK WS METAL',b'MARK WS CLOSE',
                             b'MARK WS OPEN',b'HESGoodixFrames',b'HESUSBResult',
                             b'MARK DAILY JOIN ',b'MARK DAILY SYSTEMLIGHT ',b'backlight-marketing-table',
                             b'BrightnessMilliNits',b'brightness-nits',b'MARK DAILY GAUGERX ',
                             b'MARK DAILY FG ',b'HESBatteryMillivolts',b'MARK DAILY AMPPIN ',
                             b'MARK DAILY PACK ',b'BTTLV',b'BTACK',b'BTIO',b'BTFIFO',b'BTIRQ',b'MARK EXT ms alloc=',
                             b'MARK PMIC READ ',b'MARK DAILY LIGHTOWNER ',b'MARK DAILY GAUGERAW0 ',
                             b'com.apple.private.SkyLight.brightnesscontrol',
                             b'com.apple.internal.display-params-access-privileged',
                             b'MARK DAILY MANUALLIGHT 1 0 0',b'BTID',
                             b'MARK EXT pages=',b'MARK DAILY AMPBUS ',b'DBVDEFER',
                             b'TOUCHGATE'):
                if required not in kernel:
                    raise ValueError('missing daily kernel marker '+required.decode())
            for legacy in (b'ShengAlsHidService',b'ALSSET',b'HESAutomatic',b'HESRPC',b'HESRPCReturn',
                           b'HESALSStage',b'HESALSSamples',b'HESLux',b'MARK DAILY ALS ',
                           b'stk6b9x_0_platform.config'):
                if legacy in kernel:
                    raise ValueError('unexpected automatic brightness path '+legacy.decode())
            print('HES released ADT and kernel markers: menu, Wi-Fi, ADSP, battery, light, Bluetooth, external Data, input, USB and WindowServer OK')
        if read_kernel:
            return kernel

if __name__=='__main__':
    import sys
    from pathlib import Path
    if not __debug__ or len(sys.argv)!=2:raise SystemExit('expected one release parent')
    audit(Path(sys.argv[1]).resolve(strict=True))
