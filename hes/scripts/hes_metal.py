"""Build or test the HES A840 overlay without editing the NativeMetal checkout."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import runpy
import shutil
import subprocess
import sys
import tempfile
import hes_texture_events
import hes_quartz

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT/'NativeMetal'
PATCH = ROOT/'hes/gpu/hes-a840-render.patch'
BUILDER = ROOT/'upstream/scripts/build-native-metal-plugin.py'
LIBS = {
    'System/Library/PrivateFrameworks/SkyLight.framework/Versions/A/Resources/SkyLightShaders.air64.metallib':
        '5ce42e4917a98d0d7cb8df5a632f6df995e725a8384f845f1b2f48302300f9c9',
    hes_quartz.REL: hes_quartz.FILE_SHA,
}


def stage(work, *, baldur=False, gmem=False, quartz=None, desktop=False, packets=False, overlap=False,
          present=False, composer=False, tile_bounds=False, ui_passes=False, slice_fence=False, pass_chain=False, wide_passes=False,
          turnip_passes=False,pass_cost=False,tile_order=False,fetch_runs=False,ordered_prefix=False,single_reset=False,parallel_reset=False,ready_textures=False,desktop_pool=False):
    if desktop_pool and not ready_textures:
        raise ValueError('A840 desktop pool requires the v30 retirement owner checks')
    if ready_textures and not parallel_reset:
        raise ValueError('ready textures require the checked WC backend')
    if parallel_reset and not single_reset:
        raise ValueError('parallel reset requires single reset')
    if single_reset and not ordered_prefix:
        raise ValueError('single reset requires ordered prefix')
    if ordered_prefix and not fetch_runs:
        raise ValueError('A840 ordered prefix requires fetch runs')
    if fetch_runs and not tile_order:
        raise ValueError('A840 framebuffer reader runs require ordered GMEM tiles')
    if tile_order and not pass_cost:
        raise ValueError('A840 tile ordering requires pass cost routing')
    if pass_cost and not turnip_passes:
        raise ValueError('Pass cost routing requires A840 Turnip passes')
    if turnip_passes and not wide_passes:
        raise ValueError('A840 compositor optimizations require the FP16 overlay')
    if wide_passes and not pass_chain:
        raise ValueError('A840 FP16 routing requires the chain overlay')
    if pass_chain and not slice_fence:
        raise ValueError('A840 chain requires slice fences')
    if slice_fence and not ui_passes:
        raise ValueError('A840 slice fences require compositor routing')
    if ui_passes and not tile_bounds:
        raise ValueError('A840 compositor routing requires tile bounds')
    if tile_bounds and not composer:
        raise ValueError('A840 tile bounds require the compositor path')
    if composer and not present:
        raise ValueError('compositor overlap requires ordered presentation')
    if present and not overlap:
        raise ValueError('HES ordered drawables require the single-context WindowServer build')
    if overlap and not (desktop and packets and quartz):
        raise ValueError('HES WindowServer submission requires the A840 desktop renderer')
    if desktop and not gmem:
        raise ValueError('Baldur desktop needs the A840 GMEM overlay')
    if gmem and not baldur:
        raise ValueError('The HES GMEM overlay depends on the Baldur optimizations')
    # Include local Gen8 changes that are not in the upstream Git commit.
    src = work/'NativeMetal'
    src.mkdir()
    for name in ('cpp', 'manifests', 'objc', 'rust', 'schema', 'tools'):
        shutil.copytree(SOURCE/name, src/name, symlinks=True,
                        ignore=shutil.ignore_patterns('__pycache__', 'target', '.git'))
    for name in ('Cargo.lock', 'Cargo.toml', 'LICENSE'):
        shutil.copyfile(SOURCE/name, src/name)
    rev = subprocess.check_output(['git', '-C', SOURCE, 'rev-parse', 'HEAD'])
    (src/'.driver-rev').write_bytes(rev)
    subprocess.run(['git','apply','--whitespace=error',PATCH], cwd=src, check=True,
                   env=dict(os.environ, GIT_CEILING_DIRECTORIES=str(work.resolve())))
    hes_texture_events.instrument(src)
    if baldur:
        import hes_baldur
        hes_baldur.adapt(src,gmem=gmem,desktop=desktop,packets=packets)
    if quartz is not None:
        if not gmem:
            raise ValueError('QuartzCore v12 requires GMEM')
        hes_quartz.install(src,quartz,desktop=desktop)
    if overlap:
        import hes_metal_submit
        hes_metal_submit.adapt(src)
    if present:
        import hes_metal_present
        hes_metal_present.adapt(src)
        if composer:
            hes_metal_present.composer(src)
    if tile_bounds:
        import hes_metal_tiles
        hes_metal_tiles.adapt(src)
        if ui_passes:
            hes_metal_tiles.ui_passes(src)
            if slice_fence:
                hes_metal_tiles.slice_fence(src)
                if pass_chain:
                    hes_metal_tiles.pass_chain(src)
                    hes_metal_submit.sync_metadata(src)
                    if wide_passes:
                        hes_metal_tiles.wide_passes(src)
                        if turnip_passes:
                            hes_metal_tiles.turnip_passes(src)
                        if pass_cost:
                            hes_metal_tiles.pass_cost(src)
                        if tile_order:
                            hes_metal_tiles.tile_order(src)
                            if fetch_runs:
                                import hes_metal_runs
                                hes_metal_runs.adapt(src)
                                if ordered_prefix:
                                    hes_metal_runs.ordered_prefix(src)
                                    hes_metal_runs.window_timing(src)
    if single_reset:
        import hes_metal_reset
        hes_metal_reset.adapt(src)
    if parallel_reset:
        import hes_metal_parallel
        hes_metal_parallel.adapt(src)
    if ready_textures:
        import hes_metal_ready
        hes_metal_ready.adapt(src)
    if desktop_pool:
        import hes_metal_desktop
        hes_metal_desktop.adapt(src)
    return src


def build(os_root, dest, *, baldur=False, gmem=False, quartz=False, desktop=False, overlap=False,
          present=False, composer=False, tile_bounds=False, ui_passes=False, slice_fence=False, pass_chain=False, wide_passes=False,
          turnip_passes=False,pass_cost=False,tile_order=False,fetch_runs=False,ordered_prefix=False,single_reset=False,parallel_reset=False,ready_textures=False,desktop_pool=False):
    import hes_air_pack as air
    os.environ.update(HES_A840_ONLY='1', PYTHONDONTWRITEBYTECODE='1')
    if dest.exists():
        raise FileExistsError(dest)
    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent, prefix='.hes-metal-') as td:
        work = Path(td)
        src = stage(work,baldur=baldur,gmem=gmem,desktop=desktop,packets=desktop,
                    quartz=hes_quartz.extract(os_root) if quartz else None,overlap=overlap,present=present,
                    composer=composer,tile_bounds=tile_bounds,ui_passes=ui_passes,slice_fence=slice_fence,
                    pass_chain=pass_chain,wide_passes=wide_passes,turnip_passes=turnip_passes,pass_cost=pass_cost,tile_order=tile_order,fetch_runs=fetch_runs,ordered_prefix=ordered_prefix,single_reset=single_reset,parallel_reset=parallel_reset,ready_textures=ready_textures,desktop_pool=desktop_pool)
        for rel, expected in LIBS.items():
            lib = os_root/rel
            with lib.open('rb') as f:
                if hashlib.file_digest(f, 'sha256').hexdigest() != expected:
                    raise ValueError(f'Need 26C5035r OS volume library {rel}')
            target = work/'os'/rel
            target.parent.mkdir(parents=True, exist_ok=True)
            target.symlink_to(lib.resolve())
        builder = runpy.run_path(str(BUILDER))
        mesa = builder['DEFAULT_MESA_SRC']
        env = builder['check_env'](builder['DEFAULT_MESA_ARM64E'], mesa, target='macos27')
        if not env['ok']:
            raise RuntimeError(env['errors'])
        out = work/'result'
        tar = builder['ensure_desktop_seed_air_cache_tar'](
            src, mesa, work/'host', env['tools'], work/'os', out)
        expected_tar=air.BALDUR_SEED if baldur else air.SEED.name
        if (not tar or tar.name != expected_tar or
                hashlib.sha256(tar.read_bytes()).hexdigest() != air.SEED_SHA):
            raise ValueError(f'Unexpected desktop shaders from {tar}')
        subprocess.run([sys.executable, '-B', BUILDER, '--source', src, '--target', 'macos27',
                        '--pagesize', '4096', '--work', work/'target', '--no-seed-cache',
                        '--out', out/air.BUNDLE], check=True)
        air.check_compiler(out/air.BUNDLE)
        if baldur:
            import hes_baldur
            receipt={
                'gmem': gmem,
                'source': hes_baldur.REV,
                'overlay': hes_baldur.fingerprint(src),
                'seed': expected_tar,
                'executable':hashlib.sha256((out/air.BUNDLE/air.EXE).read_bytes()).hexdigest(),
            }
            if desktop:
                receipt['desktop']=True
                receipt['packets']=True
            if overlap:
                import hes_metal_submit
                receipt['submit_rev']=hes_metal_submit.REV
            if present:
                import hes_metal_present
                receipt['client_present']=hes_metal_present.STAMP
                if composer:
                    receipt['ws_fence_rev']=hes_metal_present.REV
            if tile_bounds:
                import hes_metal_tiles
                receipt['tile_bounds']=hes_metal_tiles.STAMP
                if ui_passes:
                    receipt['ui_passes']=hes_metal_tiles.UI_STAMP
                    if slice_fence:
                        receipt['slice_fence']=hes_metal_tiles.SLICE_STAMP
                        if pass_chain:
                            receipt['pass_chain']=hes_metal_tiles.CHAIN_STAMP
                            receipt['metadata_rev']=hes_metal_submit.METADATA_REV
                            if wide_passes:
                                receipt['wide_passes']=hes_metal_tiles.WIDE_STAMP
                                if turnip_passes:
                                    receipt['turnip_passes']=hes_metal_tiles.TURNIP_STAMP
                                if pass_cost:
                                    receipt['pass_cost']=hes_metal_tiles.COST_STAMP
                                if tile_order:
                                    receipt['tile_order']=hes_metal_tiles.ORDER_STAMP
                                    if fetch_runs:
                                        import hes_metal_runs
                                        receipt['fetch_runs']=hes_metal_runs.STAMP
                                        if ordered_prefix:
                                            receipt['ordered_prefix']=hes_metal_runs.PREFIX_STAMP
            if single_reset:
                import hes_metal_reset
                receipt['single_reset']=hes_metal_reset.STAMP
            if parallel_reset:
                import hes_metal_parallel
                receipt['parallel_reset']=hes_metal_parallel.STAMP
            if ready_textures:
                import hes_metal_ready
                receipt['ready_textures']=hes_metal_ready.STAMP
            if desktop_pool:
                import hes_metal_desktop
                receipt['desktop_pool']=hes_metal_desktop.STAMP
            if quartz:
                hes_quartz.from_plugin((out/air.BUNDLE/air.EXE).read_bytes())
                receipt['quartz_air']=hes_quartz.AIR_SHA
            (out/'hes-baldur.json').write_text(json.dumps(receipt,indent=2)+'\n')
        out.rename(dest)


if __name__ == '__main__':
    import hes_air_pack
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--os-root', type=Path, required=True, help='26C5035r OS root or extracted library tree')
    ap.add_argument('--out', type=Path)
    ap.add_argument('--baldur',action='store_true',help='include reviewed A840 optimizations')
    ap.add_argument('--gmem',action='store_true',help='build the HES A840 18 MiB variant with Baldur')
    ap.add_argument('--quartz-air',action='store_true',help='include the verified local QuartzCore AIR')
    ap.add_argument('--baldur-desktop',action='store_true',
                    help='v14 with Baldur desktop, A840 GMEM and QuartzCore AIR')
    ap.add_argument('--ws-overlap',action='store_true',help='v15 with NativeMetal main mid-frame submissions')
    ap.add_argument('--client-present',action='store_true',help='v16 with ordered A840 application presentation')
    ap.add_argument('--ws-fence',action='store_true',help='v17 with NativeMetal compositor fence handling')
    ap.add_argument('--tile-bounds',action='store_true',help='v18 with A840 per-tile resolve bounds and small UI passes')
    ap.add_argument('--ui-passes',action='store_true',help='v19 with Baldur WindowServer routing for A840 FP16')
    ap.add_argument('--slice-fence',action='store_true',help='v20 A840 local GMEM synchronization')
    ap.add_argument('--pass-chain',action='store_true',help='v21 reuse the A840 GMEM cache layout between UI passes')
    ap.add_argument('--wide-passes',action='store_true',help='v22 A840 FP16 desktop routing')
    ap.add_argument('--turnip-passes',action='store_true',help='v23 YLP A840 attachment, tile and fetch policy')
    ap.add_argument('--desktop-pool',action='store_true',help='v31 A840 desktop private GPU textures, pool, retirement and display timing')
    ap.add_argument('--ready-textures',action='store_true',help='v30 prepare retired WS texture storage off the critical path')
    ap.add_argument('--parallel-reset',action='store_true',help='v29 split large A840 compositor resets after startup')
    ap.add_argument('--single-reset',action='store_true',help='v28 single UBWC initialization and CA timing')
    ap.add_argument('--ordered-prefix',action='store_true',help='v27 A840 reuse whole-pass raster ordering for the leading writer')
    ap.add_argument('--fetch-runs',action='store_true',help='v26 A840 order consecutive readers within mixed GMEM passes')
    ap.add_argument('--tile-order',action='store_true',help='v25 A840 ordered GMEM readers and tiled damage')
    ap.add_argument('--pass-cost',action='store_true',help='v24 A840 short-pass scissor and bandwidth routing')
    args = ap.parse_args()
    args.ready_textures |= args.desktop_pool
    args.parallel_reset |= args.ready_textures
    args.single_reset |= args.parallel_reset
    args.ordered_prefix |= args.single_reset
    args.fetch_runs |= args.ordered_prefix
    args.tile_order |= args.fetch_runs
    args.pass_cost |= args.tile_order
    args.turnip_passes |= args.pass_cost
    args.wide_passes |= args.turnip_passes
    args.pass_chain |= args.wide_passes
    args.slice_fence |= args.pass_chain
    args.ui_passes |= args.slice_fence
    args.tile_bounds |= args.ui_passes
    args.ws_fence |= args.tile_bounds
    args.client_present |= args.ws_fence
    args.ws_overlap |= args.client_present
    args.baldur_desktop |= args.ws_overlap
    version='31.1' if args.desktop_pool else 30 if args.ready_textures else 29 if args.parallel_reset else 28 if args.single_reset else 27 if args.ordered_prefix else 26 if args.fetch_runs else 25 if args.tile_order else 24 if args.pass_cost else 23 if args.turnip_passes else 22 if args.wide_passes else 21 if args.pass_chain else 20 if args.slice_fence else 19 if args.ui_passes else 18 if args.tile_bounds else 17 if args.ws_fence else 16 if args.client_present else 15 if args.ws_overlap else 14
    out = args.out or (hes_air_pack.GPU.with_name(f'hes-a840-render-v{version}')
                       if args.baldur_desktop else hes_air_pack.GPU)
    gmem = args.gmem or args.baldur_desktop
    build(args.os_root.resolve(),out.resolve(),baldur=args.baldur or gmem,
          gmem=gmem,quartz=args.quartz_air or args.baldur_desktop,desktop=args.baldur_desktop,
          overlap=args.ws_overlap,present=args.client_present,composer=args.ws_fence,
          tile_bounds=args.tile_bounds,ui_passes=args.ui_passes,slice_fence=args.slice_fence,
          pass_chain=args.pass_chain,wide_passes=args.wide_passes,turnip_passes=args.turnip_passes,pass_cost=args.pass_cost,tile_order=args.tile_order,fetch_runs=args.fetch_runs,ordered_prefix=args.ordered_prefix,single_reset=args.single_reset,parallel_reset=args.parallel_reset,ready_textures=args.ready_textures,desktop_pool=args.desktop_pool)
