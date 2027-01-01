"""Bigger guest UI preferences, keeping the existing display path untouched."""
import os, hashlib, plistlib, runpy, tempfile
from pathlib import Path
from hes_symbol_seed import OPTIONS, checked_file, read_policy

PREF = Path('Users/hes/Library/Preferences')
DOCK = PREF / 'com.apple.dock.plist'
AGENT = Path('Library/LaunchAgents/local.hes.screen-size.plist')

# Immutable M6 contains the legacy shell entry. Verify it here, then replace
# only that exact file in the temporary Data copy before login.
M6_FB_SIZE=1117
M6_FB_SHA='0f6355040c9f55da157513e4b7a6e33f833c666abfe47f5168a2eb57b456257f'
FB = Path("Users/hes/Desktop/重启到 Fastboot.command")
METER = Path("Users/hes/Desktop/UFS 只读测速.command")
SYSTEM_PREF = Path('Library/Preferences/.GlobalPreferences.plist')
CONTROL_CENTER = PREF / 'com.apple.controlcenter.plist'

def menu_settings(m6=False):
    # 26C5035r AppKit uses a separate autosave key for Control Center.
    # Keep the original M6 bytes for verification of the immutable seed.
    values={'NSStatusItem Visible Battery':True,'BatteryShowPercentage':True}
    if not m6:
        values.update({'NSStatusItem Visible WiFi':True,'NSStatusItem VisibleCC WiFi':True,
                       'NSStatusItem VisibleCC Battery':True})
    return values

def menu_plist(m6=False):
    return plistlib.dumps(menu_settings(m6),fmt=plistlib.FMT_BINARY,sort_keys=True)

def menu_header():
    import hashlib
    old=menu_plist(True)
    data=menu_plist()
    return ('#define HES_MENU_ORIGINAL_BYTES '+str(len(old))+'\n'
            '#define HES_MENU_ORIGINAL_SHA "'+hashlib.sha256(old).hexdigest()+'"\n'
            'static const unsigned char hes_menu_plist[]={'+','.join(map(str,data))+'};\n'
            '#include "hes-menu-defaults.h"\n')

def settings(dock, native=False, chinese=False, hidpi=False, recovery=False, trial=False, tablet=False, meter=False):
    assert not meter or tablet
    assert dock['tilesize'] == 64
    script = Path(__file__).with_name('native-ui.js' if native else 'screen-size.js').read_text()
    icons = dict(iconSize=80, textSize=16, gridSpacing=64)
    values = {
        DOCK: {**dock, 'tilesize': 80},
        PREF / '.GlobalPreferences.plist': {'NSTableViewDefaultSizeMode': 3},
        PREF / 'com.apple.finder.plist': {
            'DesktopViewSettings': {'IconViewSettings': icons},
            'StandardViewSettings': {'IconViewSettings': icons,
                                     'ListViewSettings': {'textSize': 16, 'iconSize': 32}}},
        AGENT: dict(Label=AGENT.stem, RunAtLoad=True, LimitLoadToSessionType='Aqua',
                    ProgramArguments=['/bin/sh', '-c', 'sleep 25; exec /usr/bin/osascript -l JavaScript -e "$1"', 'hes', script])
    }

    if native:
        values[PREF / 'com.apple.universalaccess.plist'] = {'AppleMenuBarFontSize': 16}
        values[AGENT]['ProgramArguments'][2] += ' guest'
    if chinese:
        assert native
        # Language only. Keep region, keyboard layout and time zone unchanged.
        for path in (SYSTEM_PREF, PREF / '.GlobalPreferences.plist'):
            values.setdefault(path, {})['AppleLanguages'] = ['zh-Hans', 'en']
    if hidpi:
        assert native and chinese
        args = values[AGENT]['ProgramArguments']
        args[-1] = Path(__file__).with_name('hidpi.js').read_text()
        args[2] = 'umask 077; sleep 25; exec /usr/bin/osascript -l JavaScript -e "$1" guest > "$HOME/HES-Display.txt" 2>&1'
    if recovery:
        assert native and chinese and not hidpi
        args = values[AGENT]['ProgramArguments']
        args[-1] = Path(__file__).with_name('display-readback.js').read_text()
        args[2] = 'umask 077; sleep 25; exec /usr/bin/osascript -l JavaScript -e "$1" guest > "$HOME/HES-Display.txt" 2>&1'
    if trial:
        assert recovery
        args = values[AGENT]['ProgramArguments']
        args[2] = Path(__file__).with_name('retina-trial.sh').read_text()
        args[-1] = Path(__file__).with_name('retina-trial.js').read_text()
    if tablet:
        assert recovery and not trial
        # Leave display mode selection entirely to System Settings.
        del values[AGENT]
        values[FB] = Path(__file__).with_name("guest-fastboot.command").read_bytes()
        if os.getenv("HES_DAILY")=="1":
            values[CONTROL_CENTER]=menu_settings(os.getenv('HES_REUSE_M6')=='1')
            values[PREF / 'com.apple.menuextra.battery.plist'] = {'ShowPercent': 'YES'}
        if meter:
            values[METER] = Path(__file__).with_name("guest-ufs-read.command").read_bytes()
        assert 'persistent-apps' not in values[DOCK] and 'persistent-others' not in values[DOCK]
    return values

def prepare(verify_only=False):
    if not __debug__: raise SystemExit('requires assertions')
    h = runpy.run_path(str(Path(__file__).with_name('prepare-od16.py')))
    base = h['out'].with_name('data-hes-symbol29.dbr')
    native = os.getenv('HES_NATIVE_UI') == '1'
    target = base.with_name('data-hes-native-ui-v2.dbr' if native else 'data-hes-large.dbr')
    chinese = os.getenv('HES_ZH_HANS') == '1'
    if chinese:
        assert native
        target = base.with_name('data-hes-zh-hans-v2.dbr')
    hidpi = os.getenv('HES_HIDPI') == '1'
    if hidpi:
        assert chinese
        target = base.with_name('data-hes-hidpi-zh-v2.dbr')
    recovery = os.getenv('HES_DISPLAY_RECOVERY') == '1'
    if recovery:
        assert chinese and not hidpi
        target = base.with_name('data-hes-display-recovery-v2.dbr')
    trial = os.getenv('HES_RETINA_TRIAL') == '1'
    if trial:
        assert recovery
        target = base.with_name('data-hes-retina-trial.dbr')
    tablet = os.getenv('HES_TABLET_UI') == '1'
    if tablet:
        assert recovery and not trial
        target = base.with_name('data-hes-tablet-manual.dbr')
    meter = os.getenv('HES_READ_METER') == '1'
    if meter:
        assert tablet and os.getenv('HES_STAGE_TOUCH') == '1'
        target = base.with_name('data-hes-tablet-read-v1.dbr')
    daily={}
    if os.getenv('HES_DAILY')=='1':
        assert meter and tablet and native
        import hes_daily
        daily=hes_daily.files()
        target=hes_daily.work()/'data-hes-daily.dbr'
        if os.getenv('HES_REUSE_M6')=='1':
            assert os.getenv('HES_EXTERNAL_SEED')=='1' and os.getenv('HES_ALB_DAILY')=='1'
            if os.getenv('HES_VIDEO')=='1' and os.getenv('HES_VIDEO_BOOT')!='1':
                target=target.resolve()
                import hes_video_seed
                hes_video_seed.reuse_m6_video(target,hes_daily.work())
            else:
                import hes_external
                hes_external.reuse_m6(target)
    sha = target.with_suffix('.sha256')
    assert checked_file(base) == '759ae0f7e92d7663a1f1c1878caeaee4d337fad4774e66c416dfd2e469d34f69'
    create = not verify_only and not target.exists() and not sha.exists()
    with tempfile.TemporaryDirectory(dir=base.parent) as tmp:
        raw = Path(tmp) / 'copy.raw'
        h['expand'](base, raw)
        with h['mount'](raw, OPTIONS + ['on','-readonly']) as m:
            policy = read_policy(m)
            expected = settings(plistlib.loads((m/DOCK).read_bytes()), native, chinese, hidpi, recovery, trial, tablet, meter)
        candidate = target
        if create:
            # Combine policy and preferences in one APFS transaction to fit the boot payload.
            source = base.with_name('data-hes-quiet.dbr')
            assert checked_file(source) == 'ef5744c1bcdc70a8f45180d3121094f904f037b7cfd71b0b419f4386f084b021'
            candidate = Path(tmp) / 'new.dbr'
            generate = runpy.run_path(str(Path(__file__).with_name('prepare-hes-bootjobs.py')))['generate']
            generate(source, candidate, policy, extra_files=expected, daily_files=daily)
        checked_file(candidate)
        check = Path(tmp) / 'verify.raw'
        h['expand'](candidate, check)
        with h['mount'](check, OPTIONS + ['on','-readonly']) as m:
            assert read_policy(m) == policy
            if os.getenv('HES_IDLE_POWER')=='1':
                import hes_user_idle
                hes_user_idle.verify_seed(m,os.getenv('HES_LANDSCAPE')=='1')
            if daily:
                import hes_location
                if hes_location.enabled():hes_location.verify_seed(m)
                hes_daily.verify(m,daily)
            if tablet: assert not (m / AGENT).exists() and not (m / AGENT).is_symlink()
            if not meter: assert not (m / METER).exists() and not (m / METER).is_symlink()
            for rel, values in expected.items():
                p = m / rel
                if rel in (FB,METER):
                    assert p.resolve() == p
                    if rel==FB and os.getenv('HES_REUSE_M6')=='1':
                        data=p.read_bytes()
                        assert len(data)==M6_FB_SIZE and hashlib.sha256(data).hexdigest()==M6_FB_SHA
                    else:assert p.read_bytes()==values
                    st=p.stat()
                    assert st.st_nlink == 1 and p.is_file()
                    assert (st.st_uid,st.st_gid,st.st_mode & 0o777)==(501,20,0o700)
                    continue
                assert p.resolve() == p and plistlib.loads(p.read_bytes()) == values
                if rel==CONTROL_CENTER and os.getenv('HES_REUSE_M6')=='1':
                    assert p.read_bytes()==menu_plist(True)
                    # Match the pre-login helper's no-follow and ownership checks.
                    parent=p.parent.stat()
                    assert parent.st_uid==501 and not (parent.st_mode&0o022), (parent.st_uid,oct(parent.st_mode))
                    assert p.stat().st_nlink==1
                st = p.stat()
                assert (st.st_uid, st.st_gid, st.st_mode & 0o777) == ((0,0,0o644) if rel in (AGENT, SYSTEM_PREF) else (501,20,0o600))
        if daily and hes_daily.JOIN in daily:
            # Ownership and mode were inspected with guest IDs above. The
            # host builder is unprivileged. Compare root-only content in a
            # separate read-only view of our own temporary copy.
            with h['mount'](check, OPTIONS + ['off','-readonly']) as m:
                p=m/hes_daily.JOIN
                assert p.resolve()==p and p.read_bytes()==daily[hes_daily.JOIN]
        if create:
            os.link(candidate, target)
            os.link(candidate.with_suffix('.sha256'), sha)
    if daily and os.getenv('HES_EXTERNAL_SEED')=='1':
        import hes_external
        hes_external.stage(hes_daily.work())
    if chinese:
        print('Verified zh-Hans primary, en fallback for system and hes user')
    print('Verified manual display selection without login agent' if tablet else 'Verified guest UI preferences, screen probe and unchanged launchd policy')

if __name__ == '__main__':
    prepare()
