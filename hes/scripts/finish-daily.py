"""Read the release itself, check APFS again, then drop only derived intermediates.
All firmware inputs, unrelated builds, prior backup and recovery boot are preserved.
"""
import hashlib,json,os,re,runpy,shutil,stat,struct,subprocess,sys,tempfile
from pathlib import Path
import hes_daily as daily
import hes_lzma
from hes_symbol_seed import OPTIONS,read_policy
from hes_large_seed import AGENT

root=daily.ROOT
def sha(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()

def desktop_readback(candidate):
    """Check the actual default entry and its linked desktop drivers."""
    import hes_external
    kernel=hes_external.audit(candidate,current=True,read_kernel=True,
                              expected_srgb=os.getenv('HES_BALDUR_SRGB')=='1')
    linked=candidate/'d121-work/kernel.macho'
    digest=hashlib.sha256(kernel).hexdigest()
    if digest!=sha(linked):
        raise ValueError('default kernel differs from preflight input')
    symbols=set(subprocess.check_output(['xcrun','nm','-j',linked],text=True).split())
    required={'_hes_gpu_ui_vote','_hesGmuUiVote','_hesObserveReadClass',
              '_hes_sync_fp16','_hes_sync_pair','_hes_sync_assist','_hes_sync_pair_sample',
              '_hes_sync_serial','_hes_sync_drain','_hes_gpu_retired','_hes_retire_votes'}
    forbidden={'_hes_gpu_posted','_hes_panel_auto_request',
               '_sheng_backlight_set_als','_sheng_als_hid_allocate',
               '_sheng_als_attach','_native_als_stats',
               '_baldur_cpu_idle_ticks','_hes_fp16_begin'}
    imu=os.getenv('HES_REUSE_M6')=='1' and os.getenv('HES_BALDUR_DESKTOP')=='1'
    (required if imu else forbidden).update(('_sheng_fastrpc_start','_sheng_tftp_attach','_native_fastrpc_stats',
        '_hes_rgb_request','_hes_rgb_register','_hes_rgb_get',
        '_hes_motion_attach','_hes_motion_hid','_hes_motion_offline','_hes_motion_interval','_hes_motion_tick',
        '_hes_haptic_tick','_hes_haptic_hid','_hes_haptic_request'))
    (required if daily.bulk_enabled() else forbidden).update(('_hes_board_rtc','_hes_rtc_status','_hes_rtc_gauge_utc'))
    (required if daily.bulk_enabled() else forbidden).update(('_hes_bulk_register','_hes_bulk_online',
        '_hes_bulk_claim','_hes_bulk_current','_hes_bulk_finish','_hes_bulk_wait'))
    (required if daily.mic_enabled() else forbidden).update(('_hes_mic_request','_hes_mic_available',
        '_hes_mic_hw_prepare','_hes_mic_hw_start_dec','_hes_mic_hw_stop','_hes_mic_hw_lost',
        '_hes_dpa_offer','_hes_dpa_client','_hes_dpa_engine','_hes_dpa_busy','_hes_dpa_wanted','_hes_dpa_notify'))
    feedback=os.getenv('HES_FRAME_BW')=='1'
    motion=os.getenv('HES_MOTION_GPU')=='1'
    if motion and not feedback:raise ValueError('missing motion bandwidth profile')
    (required if motion else forbidden).update(('_hes_gpu_busy_ticks','_hes_gpu_take_motion',
                                                '_hesGmuTagWS','_hes_ws_gpu_window'))
    for marker in (b'MARK GMU motion denied',b'MARK GMU motion ms=',b'MARK DPU RUN '):
        if (marker in kernel)!=motion:raise ValueError('unexpected motion GPU marker '+marker.decode())
    feedback_hooks={'_hes_gpu_panel_wake','_hes_gpu_frame_stamp','_hes_gpu_frame_samples'}
    (required if feedback else forbidden).update(feedback_hooks)
    if feedback and not all(os.getenv(k)=='1' for k in ('HES_WS_OVERLAP','HES_FRAME_VOTE','HES_PANEL_WAKE')):
        raise ValueError('incomplete motion feedback profile')
    for marker in (b'MARK DPU PRESSURE ',b'MARK GMU DDR ms=',b'MARK GMU DDR denied'):
        if (marker in kernel)!=feedback:raise ValueError('unexpected frame feedback marker '+marker.decode())
    blank=os.getenv('HES_BLANK_PACE')=='1'
    (required if blank else forbidden).add('_hes_panel_blanked')
    ui_memlat=os.getenv('HES_UI_MEMLAT')=='1'
    if ui_memlat and not (motion and blank and os.getenv('HES_UI_PASSES')=='1'):
        raise ValueError('incompatible memory timing profile')
    if any((tag in kernel)!=ui_memlat for tag in (b'MARK MEMLAT rc=',b'MARK MEMLAT UI ')):
        raise ValueError('packed MEMLAT profile mismatch')
    if forbidden & symbols:
        raise ValueError('unexpected frequency overrides in packed balanced kernel')
    if os.getenv('HES_GUARDED_SCANOUT')=='1' and os.getenv('HES_GMU_YIELD')!='1':
        required.add('_hes_client_async_issued')
    if daily.boot_network():required.add('_hes_read_saved_wifi')
    if os.getenv('HES_VIDEO')=='1':
        required.update(('_hes_video_probe','_vt_paravirt_attach','_hes_video_routes',
                         '_hes_video_bank','_qcom_iris_vpu_boot','_iris_media_stats','_hes_iris_recovery'))
        if b'MARK DAILY VIDEO ' not in kernel or b'MARK DAILY VTRECOVER ' not in kernel:
            raise ValueError('missing packed Iris telemetry')
        if os.getenv('HES_VIDEO_BOOT')=='1':
            import hes_video_seed
            if kernel.count(hes_video_seed.firmware())!=1:
                raise ValueError('wrong or missing stock Iris firmware in the selected kernel')
            print('Verified HES embedded stock Iris VPU firmware in default kernel')
    if required-symbols:
        raise ValueError('missing desktop driver symbols '+str(sorted(required-symbols)))
    for key in (b'MARK DVFS ms=',b'MARK PDP fc=',b'MARK LAUNCH input=',b'MARK EXECBOOST input=',
                b'MARK DPU SYNC4 ',b'BTFRONT',b'MARK DAILY QBG ',b' g%x/%x/%x/%x/%x',b'MARK HWS HWCG %u'):
        if key not in kernel:raise ValueError('missing desktop marker '+key.decode())
    report=candidate/'linked.txt'
    if not report.exists():
        with report.open('x') as f:
            print('HES v'+os.environ['HES_RENDER_VERSION']+' packed default kernel SHA-256',digest,file=f)
            print('Verified balanced CPU clocks, FP16, radio and battery paths in the packed kernel',file=f)
    if motion:print('Verified HES motion GPU XO0 reader and guarded vote with denial fallback')

def audit(candidate):
    release=candidate/'release'
    records=(release/'SHA256SUMS').read_text().splitlines()
    assert len(records)==2
    from hes_external import boot_image
    name=boot_image(release).name
    images={k:h for h,k in (v.split('  ',1) for v in records)}
    assert set(images)=={name,'HES-original-boot_a.img'}
    assert images['HES-original-boot_a.img']==sha(root/'private/boot-input/boot_a.img')
    report=(release/'preflight.txt').read_text()
    if '-EDGE-' in name:
        assert 'Edge dispatch and per-CPU 6+2 affinity mapping verified' in report
    assert 'HES daily devices' in report and 'HES ADT PCIe Wi-Fi' in report
    assert 'ARM64 touchSend: 2048' in report and images[name] in report
    if os.getenv('HES_BALDUR_DESKTOP')=='1' and os.getenv('HES_REUSE_M6')=='1':
        from hes_metal_submit import desktop_version
        version=desktop_version(os.environ)
        assert 'HES daily devices, Metal v'+version+' ' in report and os.getenv('HES_RENDER_VERSION')==version
        desktop_readback(candidate)
    else:
        linked=(candidate/'linked.txt').read_text()
        assert 'Linked ARM64 row' in linked and 'Panel cadence FIFO timing' in linked
    assert 'Traceback' not in (candidate/'linked.txt').read_text()
    for k in images:
        p=release/k
        assert p.is_file() and not p.is_symlink() and sha(p)==images[k]
        assert p.stat().st_uid==os.getuid() and not p.stat().st_mode&0o077
    img=(release/name).read_bytes()
    assert img[:8]==b'ANDROID!' and struct.unpack_from('<I',img,8)[0]==len(img)-4096==hes_lzma.image_bytes(True)
    expected=daily.files()
    if os.getenv('HES_EXTERNAL_ADSP')=='1':
        base=candidate/'external'
        names=['adsp.mbn','adsp_dtb.mbn']
        manifest=[]
        for name_part in names:
            rel=daily.FW/'audio'/name_part
            f=base/rel
            assert rel not in expected and f.resolve()==f and f.is_file()
            assert sha(f)==sha(daily.work()/'external-adsp'/name_part)
            manifest.append(f'{sha(f)}  {rel}')
        assert (base/'SHA256SUMS').read_text().splitlines()==manifest
        assert set(p for p in base.rglob('*') if p.is_file())=={base/'SHA256SUMS',*(base/daily.FW/'audio'/n for n in names)}
    h=runpy.run_path(str(Path(__file__).with_name('prepare-od16.py')))
    with tempfile.TemporaryDirectory(dir=daily.work()) as td:
        t=Path(td)
        pack=t/'ram.bin'
        pack.write_bytes(img[0x102000:])
        fat=t/'payload.img'
        hes_lzma.decode(pack,fat)
        import hes_owner_check
        print('Verified HES boot binding.',hes_owner_check.check_fat(fat))
        digest=sha(fat)
        seed=t/'guest.dbr'
        with seed.open('xb') as out:
            subprocess.run(['mtype','-i',fat,'::EFI/UniXNU/Payloads/scratch-data.img'],stdout=out,check=True)
        boot_seed_sha=sha(seed)
        if os.getenv('HES_EXTERNAL_SEED')=='1':
            import hes_external
            side=candidate/'external/hes-data.bin'
            assert side.resolve()==side and not side.stat().st_mode&0o077
            assert (side.parent/'SHA256SUMS').read_text()==sha(side)+'  hes-data.bin\n'
            seed.write_bytes(hes_external.verify(side,seed.read_bytes(),expected_network=daily.boot_network()))
        assert sha(seed)==sha(daily.work()/'data-hes-daily.dbr')
        raw=t/'guest.raw'
        # Verify the packed FAT with the same decoder and scratch budget
        # as the board, independently from Python's LZMA implementation.
        sdk=root/'private/silicium/Platforms/Honor/hesPkg/HesLzma/Sdk/C'
        subprocess.run(['xcrun','clang','-std=c11','-O2','-I',sdk,
                        root/'hes/tests/packed_sdk.c',sdk/'LzmaDec.c',
                        '-o',t/'firmware-decoder'],check=True)
        subprocess.run([t/'firmware-decoder',release/name,fat],check=True)
        h['expand'](seed,raw)
        with h['mount'](raw,OPTIONS+['on','-readonly']) as m:
            daily.verify(m,expected)
            policy=read_policy(m)
            assert not policy.get(daily.DAEMON.stem,False)
            assert not any(v and ('bluetooth' in k.lower() or 'coreaudio' in k.lower()) for k,v in policy.items())
            assert not os.path.lexists(m/AGENT)
        if daily.JOIN in expected:
            with h['mount'](raw,OPTIONS+['off','-readonly']) as m:
                p=m/daily.JOIN
                assert p==p.resolve() and p.read_bytes()==expected[daily.JOIN]
            # Never print a network name or key, even on a failed check.
            records=expected[daily.JOIN]+daily.boot_network()
            assert len(records) in (101,202)
            for i in range(0,len(records),101):
                profile=records[i:i+101]
                ssid=profile[5:5+profile[4]]
                for p in [candidate/'linked.txt',candidate/'build.log',release/'preflight.txt',release/'SHA256SUMS']:
                    report=p.read_bytes()
                    if profile[37:] in report or (len(ssid)>=6 and ssid in report):
                        raise ValueError('private network data in '+p.name)
                assert all(profile[37:] not in data for path,data in expected.items() if path!=daily.JOIN)
            print('Verified private Wi-Fi records and absence of saved keys from apps and build reports.')
        count=len(daily.code_hashes())+daily.audio_count()+daily.tools_count()
        print(f'Read back boot image, guest APFS, launch jobs and {count} trusted daily executables OK')
        if daily.PANEL_BIN in expected:
            print('Verified old control app in immutable seed for removal from temporary Data at boot')
        return digest,images[name],boot_seed_sha

def trim(candidate,digests):
    fat,image,seed=digests
    # A scratch path is shared by the build tool. Only remove this exact
    # payload if still owned by our build. Do not follow external symlinks.
    payload=root/'upstream/out/hes/macos-27.3-26C5035r/hes_macos/payload'
    if (root/'private/.ufs-diag-lock').exists():raise RuntimeError('HES build active')
    work=candidate/'d121-work'
    packed=candidate/'hes-d121'
    if not work.exists() and not packed.exists():return
    for p in (work,packed):
        assert p.parent==candidate and p.resolve()==p and p.is_dir()
    assert sha(work/'root.img')==seed and sha(packed/'decoded.img')==fat
    assert sha(packed/'hes-w00-d121-debug-v4.img')==image
    assert (candidate/'status').read_text().strip()=='verified'
    source=payload/'payload.img'
    meta=payload/'payload.json'
    if source.is_file() and not source.is_symlink() and sha(source)==fat and source.resolve()==source:
        source.unlink()
        if meta.is_file() and meta.resolve()==meta and json.loads(meta.read_text()).get('payload_sha256')==fat:
            meta.unlink()
    for folder in (work,packed):shutil.rmtree(folder)
    (candidate/'test').unlink(missing_ok=True)
    print('Removed matching scratch data and duplicate payloads. Retained the release, recovery image, checksums and logs.')

if __name__=='__main__':
    if not __debug__ or len(sys.argv) not in (2,3):raise SystemExit('Expected HES build directory')
    candidate=Path(sys.argv[1]).absolute()
    assert not candidate.is_symlink() and candidate.resolve(strict=True)==candidate
    assert candidate.parent==root/'private' and re.fullmatch('ufs-active[.][A-Za-z0-9]{6}',candidate.name)
    assert candidate.stat().st_uid==os.getuid() and not candidate.stat().st_mode&0o077
    os.umask(0o077)
    result=audit(candidate)
    if sys.argv[2:]==['--trim']:trim(candidate,result)
    elif sys.argv[2:]:raise SystemExit('unknown option')
    print('Verified',candidate/'release',result[1])
