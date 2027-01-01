# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Compile the HES-W00 SM8850P Iris VPU 4.0 + VideoToolbox paravirt objects.

Wired into hes/display/archive.py only when HES_VIDEO=1.  The resulting
objects join libHesDisplay.a (the late display archive linked into the
prelinked kernel) and are started by hes_video_probe() when the boot arg
hesvideo=1 is present.
"""
import io
import os
import runpy
import struct
import subprocess
import tarfile
from pathlib import Path

# HES uses Iris 4.0 platform glue with the common Gen2 decoder. Keep the
# shared Sheng checkout (and any work in it) on its own device's revision.
IRIS_REV = '3944d594347d39c4723e6fb41ac37018483e13e5'


def iris_sources(repo, destination, with_tests=False):
    """Read the pinned sources from the local object database, offline."""
    parts = ['kernel', 'src', 'include', 'shim', 'LICENSE']
    if with_tests:
        parts += ['tests', 'tools']
    data = subprocess.run(['git', '-C', str(repo), 'archive', '--format=tar',
                           IRIS_REV, '--', *parts], stdout=subprocess.PIPE)
    if data.returncode:
        raise RuntimeError(f'QcomIris {IRIS_REV} missing. Run git -C {repo} fetch --no-tags origin main')
    with tarfile.open(fileobj=io.BytesIO(data.stdout), mode='r:') as archive:
        for entry in archive:
            if entry.isdir():
                continue
            path = Path(entry.name)
            if not entry.isfile() or path.is_absolute() or '..' in path.parts:
                raise ValueError('unsafe Iris archive entry')
            dst = destination / path
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.write_bytes(archive.extractfile(entry).read())
    # Apply the same local changes in the build and the full-stack replay.
    # The pinned gitlink and the shared checkout remain untouched.
    base = Path(__file__).resolve().parent
    (destination / 'kernel/HesIrisRecovery.h').write_bytes((base / 'HesIrisRecovery.h').read_bytes())
    subprocess.run(['git', 'apply', '--no-index', '--whitespace=error', '-'],
                   cwd=destination, input=(base / 'hes-iris-recovery.patch').read_bytes(), check=True)
    return destination


def _move_text_const_to_data_const(obj_path: Path):
    """Move plain S_REGULAR __TEXT,__const into read-only __DATA_CONST,__const."""
    data = bytearray(obj_path.read_bytes())
    if len(data) < 32 or struct.unpack_from('<I', data, 0)[0] != 0xfeedfacf:
        return
    ncmds = struct.unpack_from('<I', data, 16)[0]
    off = 32
    text_const_offs = []
    has_data_const = False
    for _ in range(ncmds):
        cmd, sz = struct.unpack_from('<II', data, off)
        if cmd == 0x19:  # LC_SEGMENT_64
            nsects = struct.unpack_from('<I', data, off + 64)[0]
            so = off + 72
            for _ in range(nsects):
                sn = data[so:so + 16].rstrip(b'\0')
                sg = data[so + 16:so + 32].rstrip(b'\0')
                flags = struct.unpack_from('<I', data, so + 64)[0]
                if sg == b'__DATA_CONST' and sn == b'__const':
                    has_data_const = True
                elif sg == b'__TEXT' and sn == b'__const' and flags == 0:
                    text_const_offs.append(so)
                so += 80
        off += sz
    if not has_data_const and text_const_offs:
        for so in text_const_offs:
            data[so + 16:so + 32] = b'__DATA_CONST\x00\x00\x00\x00'
        obj_path.write_bytes(data)


def build(env):
    root = Path(env.get('root') or Path(env['pkg']).resolve().parents[1]).resolve()
    tree = Path(env['tree']).resolve()
    pkg = Path(env['pkg']).resolve()            # iceland/package
    out = Path(env['out']).resolve()
    compile_c = env['compile_c']
    compile_cpp = env['compile_cpp']
    make_late = env['make_late']
    objcopy = env['objcopy']
    require = env['require']

    video_dir = root / 'hes/video'
    iris_src_dir = root / 'iceland/package/video'
    iris_repo = root / 'sheng/drivers/QcomIris'
    iris_dir = iris_sources(iris_repo, out / 'video' / 'QcomIris')
    iris_src = iris_dir / 'src'
    iris_inc = iris_dir / 'include'
    iris_kern = iris_dir / 'kernel'
    iris_linux = iris_repo / 'deps/linux/drivers/media/platform/qcom/iris'
    iris_shim = iris_dir / 'shim'
    sheng_pkg = root / 'sheng/package'
    smmu_dir = tree / 'kits/ArmSmmu4K'
    if not (smmu_dir / 'ArmSmmu4KLive.h').is_file():
        smmu_dir = root / 'upstream/kits/ArmSmmu4K'

    require((iris_linux / 'iris_vpu_buffer.c').is_file(),
            f'Missing {iris_linux / "iris_vpu_buffer.c"}; run sheng/drivers/QcomIris/tools/fetch-sources.py')
    require((iris_kern / 'VtParavirt.cpp').is_file(), f'Missing {iris_kern / "VtParavirt.cpp"}')
    require((smmu_dir / 'ArmSmmu4KLive.h').is_file(), 'Missing ArmSmmu4KLive.h')

    video_out = out / 'video'
    video_out.mkdir(parents=True, exist_ok=True)

    c_flags = (
        '-I', str(video_dir),
        '-I', str(iris_src_dir),
        '-I', str(iris_inc),
        '-I', str(iris_kern),
        '-I', str(iris_shim),
        '-I', str(iris_linux),
        '-I', str(smmu_dir),
        '-I', str(sheng_pkg),
        '-Wno-sign-compare',
        '-Wno-unused-function',
        '-Wno-unused-const-variable',
    )

    c_sources = [
        (iris_src_dir / 'KaanapaliIrisBuffers.c', 'KaanapaliIrisBuffers.o'),
        (iris_src / 'IrisCore.c', 'IrisCore.o'),
        (iris_src / 'IrisHfi.c', 'IrisHfi.o'),
        (iris_src / 'IrisIova.c', 'IrisIova.o'),
        (iris_src / 'IrisMmu.c', 'IrisMmu.o'),
        (iris_src / 'IrisSession.c', 'IrisSession.o'),
        (iris_src / 'IrisSystem.c', 'IrisSystem.o'),
        (iris_linux / 'iris_vpu_buffer.c', 'iris_vpu_buffer.o'),
        (iris_src_dir / 'KaanapaliVideoCc.c', 'KaanapaliVideoCc.o'),
        (iris_src_dir / 'KaanapaliIrisVpu.c', 'KaanapaliIrisVpu.o'),
    ]

    objs = []
    for src, dst_name in c_sources:
        dst = video_out / dst_name
        flags = c_flags
        if src.name == 'KaanapaliIrisVpu.c':
            flags += ('-Diceland_video_dump_boot_state=hes_video_dump_boot_state',
                      '-Diceland_power_log=hes_video_log')
        compile_c(src, dst, flags)
        _move_text_const_to_data_const(dst)
        objs.append(dst)

    cpp_flags = (
        '-I', str(video_dir),
        '-I', str(iris_src_dir),
        '-I', str(iris_inc),
        '-I', str(iris_kern),
        '-I', str(iris_shim),
        '-I', str(iris_linux),
        '-I', str(smmu_dir),
        '-I', str(sheng_pkg),
        '-Wno-sign-compare',
        '-Wno-unused-function',
        '-Wno-unused-const-variable',
        '-Wno-unused-variable',
    )

    # Use the upstream synchronized heap mode. No encoding or additional
    # VPU power domains are requested by the HES decoder.
    cpp_flags += ('-DQCOM_IRIS_HEAP_TABLES=1',)

    media_o = video_out / 'IrisMedia.o'
    vthost_o = video_out / 'VtHost.o'
    vtpv_o = video_out / 'VtParavirt.o'
    vtpv_late = video_out / 'VtParavirt.late.o'
    probe_o = video_out / 'HesVideoProbe.o'
    power_o = video_out / 'HesVideoPower.o'

    if os.getenv('HES_VIDEO_BOOT') == '1':
        seed = runpy.run_path(str(root / 'hes/scripts/hes_video_seed.py'))
        blob = seed['firmware']()
        path = seed['STOCK'] / 'tree/vendor/firmware/vpu40_2v.mbn'
        require('"' not in str(path) and '\n' not in str(path), 'invalid firmware path')
        src = video_out / 'HesVideoFirmware.S'
        obj = src.with_suffix('.o')
        # The fixed __DATA_CONST lies immediately before retained kexts.
        # Use ordinary file-backed data, which XnuPrelink can place in its
        # own __NATIVE_DATA mapping. Only expose a const view to the driver.
        src.write_text('.section __DATA,__data\n.p2align 4\n'
                       '.globl _hes_video_firmware\n_hes_video_firmware:\n'
                       f'.incbin "{path}"\n')
        env['assemble'](src, obj)
        require(obj.read_bytes().count(blob) == 1, 'HES firmware object drift')
        objs.append(obj)
        cpp_flags += (f'-DHES_VIDEO_BOOT_BYTES={len(blob)}',)

    compile_cpp(iris_kern / 'IrisMedia.cpp', media_o, cpp_flags)
    compile_cpp(iris_kern / 'VtHost.cpp', vthost_o, cpp_flags + ('-DXNU_TARGET_OS_OSX=1',))
    compile_cpp(iris_kern / 'VtParavirt.cpp', vtpv_o, cpp_flags)
    make_late(objcopy, vtpv_o, vtpv_late, 'VtParavirt.cpp')
    compile_cpp(video_dir / 'HesVideoProbe.cpp', probe_o, cpp_flags)
    compile_cpp(video_dir / 'HesVideoPower.cpp', power_o, cpp_flags)
    for o in (media_o, vthost_o, vtpv_late, probe_o, power_o):
        _move_text_const_to_data_const(o)

    objs += [media_o, vthost_o, vtpv_late, probe_o, power_o]
    return objs
