"""Build the HES APFS boot helper with a volatile Open Directory seed, preserving Apple trust modules."""
from pathlib import Path
import os, subprocess, struct, hashlib, runpy, sys, tempfile
root=Path(__file__).resolve().parents[2]
w=Path(sys.argv[1])
base=Path(os.environ.get('HES_SYSTEM_TRUST',root/'private/d105-work/system-trust.bin'))
assert hashlib.sha256(base.read_bytes()).hexdigest()=='002db2e6ee9000c891bad43247bfa9c55ad6d3b2ee62e6c0b9e1965e78926da6'
rt=runpy.run_path(str(root/'upstream/scripts/build-boot-runtime.py'))
with tempfile.TemporaryDirectory(dir=w) as tmp:
    tmp=Path(tmp)
    original=(root/'upstream/scripts/macos-boot-shims/apfs_boot_util.c').read_text()
    assert original.count('return 0;') == 1
    code = r'''
    if (geteuid() == 0) {
        int result = od_seed("/System/Library/OpenDirectory/Configurations/Search.plist",
                             "/System/Volumes/Data/Library/Preferences");
        fprintf(stderr, "HES OD seed status=%d\n", result);
    }
    return 0;
'''
    source=tmp/'apfs_boot_util.c'
    # Offline provisioning is independent of the hardware translation granule.
    source.write_text(original if os.getenv('HES_OFFLINE_OD')=='1' or rt['resolve_pagesize']()==16384 else '#include "od-seed.h"\n'+original.replace('return 0;',code))
    if os.getenv('HES_METAL')=='1' and os.getenv('HES_OFFLINE_OD')=='1':
        # Isolate constructors and binding failures from both required mount phases.
        probe=r'''
    const char *plugin = "/Library/GPUBundles/NativeAdrenoMetal.bundle/Contents/MacOS/NativeAdrenoMetal";
    if (argc == 2 && !strcmp(argv[1], "--hes-metal-check")) {
        alarm(30);
        char msg[96];
        const char start[] = "GPU PROBE LOAD START";
        (void)write(STDERR_FILENO, start, sizeof(start)-1);
        void *image = dlopen(plugin, RTLD_NOW | RTLD_LOCAL | RTLD_FIRST);
        void *principal = image ? dlsym(image, "OBJC_CLASS_$_NativeAdrenoMetalDevice") : NULL;
        const char *why = principal ? NULL : dlerror();
        const char *reason = why ? why : "";
        // Preserve the reason, rather than the repeated absolute dlopen path.
        const char *detail = strstr(reason, "): ");
        if (detail) reason = detail + 3;
        snprintf(msg, sizeof(msg), "GPU PROBE LOAD %d CLASS %d %.66s", !!image, !!principal, reason);
        for (char *s = msg; *s; ++s) if (*s < 32 || *s > 126) *s = ' ';
        (void)write(STDERR_FILENO, msg, strlen(msg));
        _exit(principal ? 0 : 1);
    }
    int visible = access(plugin, R_OK);
    int why = visible ? errno : 0;
    (void)dlerror();
    int ready = !visible && dlopen_preflight(plugin);
    const char *detail = ready || visible ? NULL : dlerror();
    char msg[96];
    snprintf(msg, sizeof(msg), "GPU PROBE access=%d ready=%d %.61s", why, ready, detail ? detail : "");
    for (char *s = msg; *s; ++s) if (*s < 32 || *s > 126) *s = ' ';
    (void)write(STDERR_FILENO, msg, strlen(msg));
    if (ready && argc == 2 && !strcmp(argv[1], "2")) {
        char self[] = "/System/Library/Filesystems/apfs.fs/Contents/Resources/apfs_boot_util";
        char *args[] = {self, "--hes-metal-check", NULL};
        char *env[] = {NULL};
        pid_t pid;
        int rc = posix_spawn(&pid, self, NULL, NULL, args, env);
        if (rc) {
            snprintf(msg, sizeof(msg), "GPU PROBE LOAD SPAWN ERR %d", rc);
            (void)write(STDERR_FILENO, msg, strlen(msg));
        }
    }
    return 0;
'''
        if os.getenv('HES_QUIET_BOOT')=='1':
            # No diagnostic subprocess or duplicate dlopen on the mount path.
            probe='    return 0;'
        source.write_text('#include <dlfcn.h>\n#include <errno.h>\n#include <unistd.h>\n#include <string.h>\n#include <spawn.h>\n'+original.replace('return 0;',probe))
    daily=os.getenv('HES_DAILY')=='1'
    if daily and os.getenv('HES_REUSE_M6')=='1':
        from hes_large_seed import menu_header
        assert os.getenv('HES_EXTERNAL_SEED')=='1'
        text=source.read_text()
        assert text.count('main(int argc, char **argv)\n{')==1
        text=text.replace('main(int argc, char **argv)\n{','''main(int argc, char **argv)
{
    if(argc==2 && (!strcmp(argv[1],"1") || !strcmp(argv[1],"2")) && !geteuid()){
        (void)hes_retire_controls("/System/Volumes/Data/Users/hes/Desktop",0);
        (void)hes_menu_defaults("/System/Volumes/Data/Users/hes/Library/Preferences");
        (void)hes_localtime("/System/Volumes/Data/private/etc",0);
    }''')
        includes='#include "retire-controls.h"\n#include "hes-localtime.h"\n'+menu_header()
        if os.getenv('HES_IDLE_POWER')=='1':
            import hes_user_idle
            landscape=os.getenv('HES_LANDSCAPE')=='1'
            power_reader=os.getenv('HES_ROOT_STAGE')=='1' and os.getenv('HES_UFS_DATA')!='1'
            if power_reader:
                payload=Path(__file__).with_name('guest-power.command').read_bytes()
                assert payload.startswith(b'#!/bin/zsh -f\n') and b'\0' not in payload and len(payload)<8192
                includes+=('#define HES_POWER_READER 1\nstatic const unsigned char hes_power_reader[]={'+
                           ','.join(map(str,payload))+'};\n')
                import hes_daily
                sample=hes_daily.avc_fixture()
                if sample:
                    (tmp/'hes-chart.mp4').write_bytes(sample)
                    includes+='''#define HES_AVC_CHART 1
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
static const unsigned char hes_avc_chart[]={
#embed "hes-chart.mp4"
};
#pragma clang diagnostic pop
'''
                if hes_daily.bulk_enabled():
                    bt=Path(__file__).with_name('guest-bluetooth.command').read_bytes()
                    assert bt.startswith(b'#!/bin/zsh -f\n') and b'\0' not in bt and len(bt)<8192
                    includes+=('static const unsigned char hes_bluetooth[]={'+
                               ','.join(map(str,bt))+'};\n')
                    if os.getenv('HES_DFPS')=='1':
                        refresh=Path(__file__).with_name('guest-refresh.command').read_bytes()
                        assert refresh==b'#!/bin/zsh -f\nexec /private/var/ngpu/bin/hes-refresh\n'
                        includes+=('#define HES_GUEST_REFRESH 1\nstatic const unsigned char hes_refresh[]={'+
                                   ','.join(map(str,refresh))+'};\n')
                    device=Path(__file__).with_name('guest-device.command').read_bytes()
                    assert device==b'#!/bin/zsh -f\nexec /private/var/ngpu/bin/hes-device\n'
                    includes+=('static const unsigned char hes_device[]={'+
                               ','.join(map(str,device))+'};\n')
                    devices=Path(__file__).with_name('guest-devices.command').read_bytes()
                    assert devices==b'#!/bin/zsh -f\nexec /private/var/ngpu/bin/hes-bluetooth\n'
                    includes+=('static const unsigned char hes_devices[]={'+
                               ','.join(map(str,devices))+'};\n')
                    from hes_large_seed import M6_FB_SIZE,M6_FB_SHA
                    menu=Path(__file__).with_name('guest-fastboot.command').read_bytes()
                    assert b'/private/var/ngpu/bin/hes-fbmenu' in menu and b'.hes-fastboot-once' not in menu
                    includes+=('static const unsigned char hes_menu_entry[]={'+
                               ','.join(map(str,menu))+'};\n')
                    transfer=Path(__file__).with_name('guest-transfer.command').read_bytes()
                    assert transfer==b'#!/bin/zsh -f\nexec /private/var/ngpu/bin/hes-usb --window\n'
                    includes+=('static const unsigned char hes_transfer[]={'+
                               ','.join(map(str,transfer))+'};\n')
                    script=Path(__file__).with_name('guest-lighting.command').read_bytes()
                    assert script==b'#!/bin/zsh -f\nexec /private/var/ngpu/bin/hes-rgb\n'
                    includes+=('#define HES_LIGHTING 1\nstatic const unsigned char hes_lighting[]={'+
                               ','.join(map(str,script))+'};\n')
            includes+=hes_user_idle.header(landscape)
            anchor='        (void)hes_localtime('
            assert text.count(anchor)==1
            policy=f'hes_user_idle("/System/Volumes/Data/{hes_user_idle.DIR}",0)'
            extra='        (void)'+policy+';\n'
            if landscape:
                entry='main(int argc, char **argv)\n{'
                assert text.count(entry)==1
                text=text.replace(entry,entry+'''
    if(argc==2 && !strcmp(argv[1],HES_LAND_ARG))return hes_land_login();''')
                extra='        int idle='+policy+';\n'+'''
        int placed=hes_install_once("/System/Volumes/Data/Library/LaunchAgents",0,
            HES_LAND_PLIST,".hes-orientation.tmp",hes_land_plist,sizeof hes_land_plist,0);
        hes_land_report("seed",placed,idle,0,0);
'''
            if power_reader:
                if sample:
                    extra+=('        (void)hes_install_once("/System/Volumes/Data/Users/hes/Desktop",501,\n'
                            '            "离线播放测试.mp4",".hes-chart.tmp",hes_avc_chart,sizeof hes_avc_chart,0);\n')
                extra+=('        (void)hes_install_once("/System/Volumes/Data/Users/hes/Desktop",501,\n'
                        '            "电量与功率.command",".hes-power.tmp",hes_power_reader,sizeof hes_power_reader,0);\n')
                if hes_daily.bulk_enabled():
                    extra+=('        (void)hes_install_once("/System/Volumes/Data/Users/hes/Desktop",501,\n'
                            '            "灯效控制.command",".hes-rgb.tmp",hes_lighting,sizeof hes_lighting,0);\n'
                            '        (void)hes_install_once("/System/Volumes/Data/Users/hes/Desktop",501,\n'
                            '            "蓝牙状态.command",".hes-bt.tmp",hes_bluetooth,sizeof hes_bluetooth,0);\n'
                            '        (void)hes_install_once("/System/Volumes/Data/Users/hes/Desktop",501,\n'
                            '            "蓝牙设备.command",".hes-devices.tmp",hes_devices,sizeof hes_devices,0);\n'
                            '        (void)hes_install_once("/System/Volumes/Data/Users/hes/Desktop",501,\n'
                            '            "本机与定位.command",".hes-device.tmp",hes_device,sizeof hes_device,0);\n'
                            '        (void)hes_install_once("/System/Volumes/Data/Users/hes/Desktop",501,\n'
                            '            "USB 文件传输.command",".hes-transfer.tmp",hes_transfer,sizeof hes_transfer,0);\n')
                    extra+=f'''        int menuDir=open("/System/Volumes/Data/Users/hes/Desktop",O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW_ANY);
        if(menuDir>=0){{
            (void)hes_checked_install(menuDir,"重启到 Fastboot.command",".hes-fbmenu.tmp",
                501,20,0700,{M6_FB_SIZE},"{M6_FB_SHA}",hes_menu_entry,sizeof hes_menu_entry);
            close(menuDir);
        }}
'''
                    if os.getenv('HES_DFPS')=='1':
                        extra+=('        (void)hes_install_once("/System/Volumes/Data/Users/hes/Desktop",501,\n'
                                '            "刷新率.command",".hes-refresh.tmp",hes_refresh,sizeof hes_refresh,0);\n')
            import hes_location
            if hes_location.enabled():
                includes+=hes_location.header()
                extra+=f'''        if(hes_location_jobs_restore("/System/Volumes/Data/{hes_location.DIR}",0)){{
            const char applied[]="GPU PROBE HES WLANLOC restore";
            (void)write(STDERR_FILENO,applied,sizeof applied-1);
        }}
'''
            text=text.replace(anchor,extra+anchor)
        source.write_text(includes+text)
    folder=tmp/'bootshim'
    folder.mkdir()
    exe=folder/'apfs_boot_util'
    sdk=subprocess.check_output(['xcrun','--sdk','macosx','--show-sdk-path'],text=True).strip()
    subprocess.run(['xcrun','--sdk','macosx','clang','-target','arm64e-apple-macos27.0',
                    '-isysroot',sdk,'-O2','-Wall','-Werror','-I',root/'hes/scripts',source,'-o',exe],check=True)
    subprocess.run(['codesign','--force','--sign','-','--pagesize',str(rt['resolve_pagesize']()),
                    '--identifier','org.unixnu.apfs_boot_util',exe],check=True)
    empty=tmp/'empty'
    empty.write_bytes(b'NGPUADD2'+struct.pack('<IIQ',0,0,24))
    metal=os.getenv('HES_METAL')=='1'
    packed_seed=metal and os.getenv('HES_AIR_PACK')=='1'
    if metal:
        empty=tmp/'metal.bin'
        assert os.getenv('HES_DESKTOP')=='1' and rt['resolve_pagesize']()==4096
        plugin=root/'private/gpu'
        bundle=plugin/'NativeAdrenoMetal.bundle'
        subprocess.run(['codesign','--verify','--strict',bundle],check=True)
        if packed_seed:
            import hes_air_pack
            assert os.getenv('HES_A840_ONLY')=='1'
            plugin=hes_air_pack.stage(tmp)
        rt['script']('make-gpu-addon.py','--publish','--no-daemon','--prefix','GPUBundles',
                     '--allow-no-shader-cache',empty,env=dict(os.environ,ADRENO_PLUGIN_DIR=str(plugin)))
    addon=tmp/'boot-shims.bin'
    extra=[]
    audio_count=0
    if daily:
        # Match the macOS runtime builder. XNU already redirects only its
        # existing unavailable-daemon list when this executable is present.
        # Without it, callers can sit in launchd's retry queue indefinitely.
        absent=tmp/'absent'
        rt['script']('absent-service/build.py',absent,'macos27','--pagesize',str(rt['resolve_pagesize']()))
        extra=['bin',absent/'bin']
        import hes_daily
        hes_daily.build_tools(absent/'bin')
        if hes_daily.mic_enabled():
            for sub,tools in hes_daily.audio_addons():
                rel=tools['prefix']
                dst=hes_daily.work()/sub
                tools['build'](dst)
                extra+=[str(rel),dst/rel.name]
                audio_count+=1
        assert audio_count==hes_daily.audio_count()
    rt['script']('addon-add-dir.py',empty,addon,'bootshim',folder,*extra)
    if packed_seed:
        hes_air_pack.store_text(addon)
    hashes=rt['addon_hashes'](addon,tmp/'verify')
    assert len(hashes)==1+int(metal)+int(daily)+audio_count+(hes_daily.tools_count() if daily else 0) and (tmp/'verify/bootshim/apfs_boot_util').is_file()
    if daily:
        import hes_daily
        assert (tmp/'verify/bin/unixnu-absentd').read_bytes()==(absent/'bin/unixnu-absentd').read_bytes()
        hes_daily.verify_native_ui(tmp/'verify')
        hes_daily.verify_audio(tmp/'verify',hashes)
        hes_daily.verify_tools(tmp/'verify',hashes)
        hashes=sorted(hashes+hes_daily.code_hashes())
    rt['script']('trust-append-module.py',base,w/'trust.bin',*hashes)
    addon.replace(w/'bootshim.bin')
    print('Boot addon CDHashes',hashes)
