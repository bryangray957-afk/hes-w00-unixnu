"""Read-only volume and WindowServer checks. Never follow links into the host OS."""
import plistlib, subprocess as sp, re, struct
from policies import images,p,work,root,cache,components,sys,json
tc=work/'system-trust.bin'
sp.run([sys.executable,root/'upstream/scripts/bundle-ipsw-trust.py',tc,
        *[cache/components[k][0].split('/')[-1] for k in ('StaticTrustCache','Cryptex1,SystemTrustCache','Cryptex1,AppTrustCache')]],check=True)
data=tc.read_bytes()
count,*starts=struct.unpack_from('<4I',data)
assert count==3
hashes={data[i:i+20] for start in starts for i in range(start+24,start+24+24*struct.unpack_from('<I',data,start+20)[0],24)}
mount=work/'check'
mount.mkdir(exist_ok=True)
report={}
for n,path in images.items():
    sp.run(['hdiutil','attach','-readonly','-nobrowse','-mountpoint',mount,path],check=True,stdout=sp.DEVNULL)
    try:
        info=plistlib.loads(sp.check_output(['diskutil','info','-plist',mount]))
        uuid=info['VolumeUUID'].upper()
        assert uuid==p['root'][n.lower()+'_volume_uuid']
        report[n]={'uuid':uuid,'bytes':path.stat().st_size}
        library=mount/'System/Library'
        if n=='OS':
            jobs=library/'LaunchDaemons'
            job=plistlib.loads((jobs/'com.apple.WindowServer.plist').read_bytes())
            binary=(mount/job['ProgramArguments'][0].lstrip('/')).resolve()
            assert binary.is_relative_to(mount) and binary.name=='WindowServer'
            sp.run(['codesign','--verify','--strict',binary],check=True)
            signature=sp.check_output(['codesign','-dvvv','--arch','arm64e',binary],stderr=sp.STDOUT)
            cd=re.search(rb'^CDHash=(\w+)',signature,re.M)[1].decode()
            assert bytes.fromhex(cd) in hashes
            deps=sp.check_output(['otool','-arch','arm64e','-L',binary],text=True)
            required=[l.strip().split()[0] for l in deps.splitlines()[1:] if ', weak)' not in l]
            report[n].update(argv=job['ProgramArguments'],cdhash=cd,required=required,
                jobs=sorted(x.stem for x in jobs.glob('*.plist') if x.stem in ['com.apple.'+j for j in ('WindowServer','loginwindow','notifyd','logd','displaypolicyd')]))
        if n=='SystemOS':
            dyld=library/'dyld/dyld_shared_cache_arm64e'
            listing=sp.check_output([work/'bin/ipsw','dyld','info','--dylibs',dyld],text=True)
            (work/'dyld.txt').write_text(listing)
            libs=set(re.findall(r'\s(/(?:System|usr)/[^\n]+)$',listing,re.M))
            assert set(report['OS']['required'])<=libs
            frameworks=['SkyLight','IOSurface','CoreGraphics','Metal','IOMobileFramebuffer']
            assert all(any(l.endswith('/'+key) for l in libs) for key in frameworks)
            report[n].update(frameworks=frameworks,cache_bytes=sum(x.stat().st_size for x in dyld.parent.glob(dyld.name+'*')))
    finally:
        sp.run(['hdiutil','detach',mount],check=True)
(work/'graphics.json').write_text(json.dumps(report,indent=2))
print('WindowServer signature, trust, launch job, direct dependencies and volume IDs OK')
