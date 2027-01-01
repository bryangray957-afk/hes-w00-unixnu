"""Build the HES desktop profile from typed tables, independently of the D45 diagnostics."""
from pathlib import Path
import hashlib
import json
import os
import re
import tomllib
import hes_handoff
import hes_hygiene
import hes_memory as mem
import hes_screen as screen

def dump(spec):
    """Restricted TOML writer for the board schema. Roundtrip every value."""
    def scalar(value):
        if isinstance(value,(str,bool,int)):return json.dumps(value,ensure_ascii=False)
        if isinstance(value,(list,tuple)):return '['+','.join(map(scalar,value))+']'
        raise TypeError('unsupported HES board value')
    def key(s):
        return s if re.fullmatch('[a-zA-Z0-9_-]+',s) else scalar(s)
    out=[]
    def table(parents,items):
        fields=[(k,v) for k,v in items.items() if not isinstance(v,dict)]
        if fields and parents:out.append('['+'.'.join(map(key,parents))+']')
        for k,v in fields:out.append(key(k)+' = '+scalar(v))
        for k,v in items.items():
            if isinstance(v,dict):table((*parents,k),v)
    table((),spec)
    text='\n'.join(out)+'\n'
    if tomllib.loads(text)!=spec:raise ValueError('board TOML roundtrip failed')
    return text

def settings(env,domain,digest,trust):
    def on(key):
        v=env.get('HES_'+key,'0')
        if v not in ('0','1'):raise ValueError('invalid HES_'+key)
        return v=='1'
    def require(*keys):
        for k in keys:
            if not on(k):raise ValueError('desktop needs HES_'+k)
    require('DAILY','SYSTEM_ROOT','ACTIVE_BATCH','DATA_ROOT','DESKTOP','OFFLINE_OD',
            'METAL','DPU','TABLET_UI','STORE_PROBE','QUIET_BOOT','HWSCHED_RENDER',
            'HWSCHED_PROBE','A840_ONLY','PERSONA_DIAG','AUTO_LOGIN','HIGH_RAM')
    if on('PERSIST_DATA'):raise ValueError('unsupported desktop persistence')
    if domain!='VerifiedRoot.OwnerBootSet.v1' or not re.fullmatch('[0-9a-f]{96}',digest) or not re.fullmatch('[0-9a-f]{64}',trust):
        raise ValueError('invalid desktop provenance')
    board=tomllib.loads((mem.BOARD/'board.toml').read_text())
    desk=mem.PROFILE['desktop']
    if (board['board']['name'],board['board']['soc'],board['board']['os_profile'])!=('hes','SM8850P','macos-27.3-26C5035r'):
        raise ValueError('unexpected board')
    board['board']['description']=desk['description']
    board['device_tree']['source']=desk['source' if on('EDGE') else 'smp_source']
    p=board['payload']
    menu=on('BOOT_MENU')
    p.update(title='macOS 27.3 (HES-W00)' if menu else 'HONOR HES-W00 D121 XNU fileset diagnostic',
             size_mib=desk['size_mib'],timeout=3 if menu else 1,trust_cache_sha256=[trust])
    p['adt'].update(root_match_volume_uuid=desk['root_uuid'],packed_data_ramdisk=True,
                    persistent_data=True,owned_memory_size=hex(mem.WINDOW),owned_memory_floor=hex(mem.FLOOR),
                    owned_memory_excluded_ranges=mem.MEM['excluded_slots'],
                    owned_memory_outside_ranges=mem.MEM['outside_slots'],owned_memory_outside_reserved=mem.kept())
    # persistent_data is the userland persona toggle. The actual backend
    # remains RAM unless the separate HES_UFS_DATA gate is selected.
    chosen=board['adt']['chosen']
    chosen['u32']['ephemeral-storage']=0
    chosen['string']={'owner-boot-manifest-domain':domain}
    chosen['bytes']={'boot-manifest-hash':digest}
    defaults=board['adt']['defaults']['u32']
    defaults.update({'kern.maxvnodes':65536 if on('ALB_DAILY') else 32768,'kern.vm_compressor':2})
    if on('ALB_DAILY'):defaults['hes-idle-smp']=1
    args=[]
    if on('VIDEO'):args.append('hesvideo=1')
    args.append('memory-outside=0')
    if menu:args.append('-v')
    args+=['debug=0x100','keepsyms=1','window-auto=0',
           'vm_compression_limit='+str((4<<30)//(16384 if on('VM16K') else 4096)),
           'vm_max_num_swap_files=1','use_contiguous_hint=0',*desk['root_args']]
    if not on('VM16K'):args.append('cs-lazy=1')
    args.append('smp=1')
    trace=hes_hygiene.tracing(env)
    if trace:
        require('APP_BASELINE')
        args.extend(['hes-irq-trace=1'])
        if on('EDGE_INPUT'):
            require('EDGE','ALB_DAILY')
            defaults['hes-preempt-trace']=1
        else:args.append('hes-preempt-trace=1')
        args.append('ml-timeout-interrupt-masked-b='+hes_hygiene.LIMIT)
    else:
        if 'machine-timeouts' in chosen:raise ValueError('conflicting timeout profile')
        chosen['machine-timeouts']={'u64':dict(hes_hygiene.DAILY)}
        defaults[hes_hygiene.GUARD]=1
    if on('EDGE'):args.append('armcpu-edge=1')
    if on('C4'):require('ALB_DAILY','EDGE','IDLE_POWER')
    else:args.append('armcpu-spi-ipi=1')
    args+=['armcpu-self-ipi=1','armcpu-spi-cpu=0','hes-gpu=11']
    isolation=env.get('HES_ISOLATE_DEXT','0')
    if isolation=='hid':args.append('hes-hid-only=1')
    elif isolation=='1':args.append('dk=0x1001')
    elif isolation!='0':raise ValueError('unsupported dext setting')
    args.append('hes-hwsched=2')
    if on('UFS_DATA'):
        require('REUSE_M6','UFS_MCQ','UFS_WIDE','BALDUR_DESKTOP','EXTERNAL_SEED')
        args.append('hes-data=2')
    args.extend(desk['gpu_args'])
    if on('DYLD_ALIGN16K'):args.append('dyld-align16k=1')
    args.append('vsync=60')
    if on('WS_TRIPLE') or on('FIXED_REFRESH'):
        require('AIR_PACK','INTF_120','FRAME_FLOW','TABLET_UI')
        if on('ICELAND_CA'):raise ValueError('mixed CA policies')
        if on('FIXED_REFRESH'):args.append('vsync-fixed=1')
        if on('WS_TRIPLE'):args.append('ca-triple-buffer=1')
        if on('DESKTOP_POOL'):
            require('READY_TEXTURES')
            args.append('ca-free-wakeup=1')
    elif on('ICELAND_CA'):
        require('AIR_PACK')
        args+=['ca-triple-buffer=1','ca-free-wakeup=1','ci-mps=0']
    args.append('hes-dpu=3')
    if on('HEART'):args.append('hes-heart=1')
    args.append('hes-fbmenu=1')
    scale=env.get('HES_DESKTOP_SCALE','2')
    if scale not in ('2','3'):raise ValueError('bad desktop scale')
    if scale=='3':require('APP_BASELINE')
    args+=['fb-half=2','offline-legacy-unit-scale='+scale,'timebase-hz=24000000',
           'timebase-user=1',hes_hygiene.mask(trace),'boot-payload-release=1',*desk['display_args']]
    if on('REUSE_M6') and on('FAST_PRESENT'):
        args+=[hes_handoff.RETIRE_ARG,hes_handoff.RADIO_ARG]
    else:args.append(hes_handoff.LEGACY_RETIRE)
    if len(set(a.partition('=')[0] for a in args))!=len(args):raise ValueError('duplicate boot option')
    hes_hygiene.verify(args,None,on('EDGE_INPUT'),trace)
    if on('UFS_DATA'):
        line,missing=hes_handoff.replay(' '.join(args))
        if missing or len(line)>=hes_handoff.CAPACITY:raise ValueError('boot argument overflow')
    p['kernel_args']=args
    require('UNOCCLUDED','NO_ISLAND')
    if on('ICELAND_DISPLAY') or on('CA_BGRA'):raise ValueError('mixed display handoffs')
    srgb,bgra=on('BALDUR_SRGB'),on('BALDUR_BGRA')
    if srgb or bgra:
        from hes_metal_submit import desktop_version
        require('BALDUR_DESKTOP','GUARDED_SCANOUT')
        if env.get('HES_RENDER_VERSION')!=desktop_version(env):raise ValueError('wrong Metal profile')
    if srgb:require('WS_OVERLAP')
    if bgra and on('CLIENT_PRESENT'):raise ValueError('BGRA/client present')
    # This helper checks the donor profile and exact SkyLight patch rows.
    text=screen.unoccluded(dump(board),outline=True,menu_edges=True,bgra=bgra,srgb=srgb)
    import hes_identity
    spec=tomllib.loads(text)
    hes_identity.configure(spec,env)
    return spec

def owner_set(pins):
    if len(pins)!=(61774592-57510656)//512*32:raise ValueError('invalid page-pin table')
    domain='VerifiedRoot.OwnerBootSet.v1'
    owner=bytearray(domain.encode()+bytes(1))
    # Match XNU's one-byte root and cache roles in native_owner_publish_boot_manifest.
    for role,uuid in enumerate((mem.PROFILE['desktop']['root_uuid'],'6678E466-2F88-4C56-9408-DC7361BAA0BA'),1):
        owner.append(role)
        owner.extend(hashlib.sha384(b'UniXNU.HES.PagePins.v1\0'+uuid.encode()+pins).digest())
    return domain,bytes(owner)

def write(work,board,manifest):
    from hes_high_ram import check_geometry,check_budget_args
    if json.loads((work/'kernel.json').read_text())['page_size']!=4096:
        raise ValueError('the HES high bank requires 4K hardware pages')
    mem.verify()
    check_geometry(work/'kernel.macho')
    pins=bytes.fromhex(''.join(re.findall(r'\\x(..)',(work/'display/PagePins.inc').read_text())))
    domain,owner=owner_set(pins)
    spec=settings(os.environ,domain,hashlib.sha384(owner).hexdigest(),hashlib.sha256((work/'trust.bin').read_bytes()).hexdigest())
    check_budget_args(spec['payload']['kernel_args'])
    (work/'owner-set.bin').write_bytes(owner)
    (board/'board.toml').write_text(dump(spec))
    (work/'ram-manifest.json').write_bytes(manifest)
