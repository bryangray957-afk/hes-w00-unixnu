"""Offline 01AUJA size experiment. No device commands. Requires the pinned private inputs.

Run python3.14 -B hes/scripts/build-compact-menu.py for a disposable test.
Use --keep to retain a separate unsigned image after the checks. APFS and
FAT creation times vary. Never overwrite the original test or daily build.
"""
import argparse
import hashlib
import os
from pathlib import Path
import plistlib
import runpy
import struct
import subprocess
import tempfile

import hes_daily as hw
import hes_large_seed as ui
import hes_lzma
from hes_symbol_seed import OPTIONS, checked_file, read_policy

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
PRIVATE = ROOT / "private"
BASE = PRIVATE / "ufs-active.xfK3XM/unsigned/HES-xfK3XM-daily-menu-unsigned.img"
FW = PRIVATE / "silicium/Build/hesPkg/DEBUG_CLANGPDB"
SDK = PRIVATE / "silicium/Platforms/Honor/hesPkg/HesLzma/Sdk/C"
PY = PRIVATE / "shim-test/bin/python"
FILES = ("unixnu.toml", "kernel.macho.gpuaddon", "kernel.macho.trustcache",
         "scratch-data.img", "kernel.macho.adt", "kernel.macho")
STORE = 0x102000

def run(*args, **kwargs):
    subprocess.run(args, check=True, **kwargs)

def seed(work):
    # Rebuild on a clean seed. Never delete radio files from a personal APFS
    # volume and repack it, as private data might survive in unused blocks.
    jobs = runpy.run_path(str(HERE / "prepare-hes-bootjobs.py"))
    expand, mount = (jobs["h"][key] for key in ("expand", "mount"))
    opts = OPTIONS + ["on", "-readonly"]
    raw = work / "daily.raw"
    expand(work / "scratch-data.img", raw)
    with mount(raw, opts) as m:
        run("codesign", "--verify", "--strict", m / hw.PANEL)
        files = {p.relative_to(m): p.read_bytes() for p in (m / hw.PANEL).rglob("*") if p.is_file()}
        assert len(files) == 3
        policy = read_policy(m)
    defaults = PRIVATE / "hes16/data-hes-symbol29.dbr"
    assert checked_file(defaults) == "759ae0f7e92d7663a1f1c1878caeaee4d337fad4774e66c416dfd2e469d34f69"
    expand(defaults, work / "defaults.raw")
    with mount(work / "defaults.raw", opts) as m:
        assert read_policy(m) == policy
        prefs = ui.settings(plistlib.loads((m / ui.DOCK).read_bytes()), native=True,
                            chinese=True, recovery=True, tablet=True, meter=True)
    source = PRIVATE / "hes16/data-hes-quiet.dbr"
    assert checked_file(source) == "ef5744c1bcdc70a8f45180d3121094f904f037b7cfd71b0b419f4386f084b021"
    result = work / "compact.dbr"
    jobs["generate"](source, result, policy, extra_files=prefs, daily_files=files)
    expand(result, work / "check.raw")
    run("fsck_apfs", "-n", work / "check.raw")
    with mount(work / "check.raw", opts) as m:
        assert read_policy(m) == policy
        for rel, obj in {**files, **prefs}.items():
            data = (m / rel).read_bytes()
            assert (data if isinstance(obj, bytes) else plistlib.loads(data)) == obj
        for path in (hw.JOIN, hw.CLIENT, hw.DAEMON, hw.HAL, hw.FW/"audio/adsp.mbn",
                     hw.FW/"kiwi/amss20.bin", hw.FW/"bt/hmtnv20.b2e", ui.AGENT):
            assert not (m / path).exists()
        run("codesign", "--verify", "--strict", m / hw.PANEL)
    return result

def make_fat(work, base):
    (work / "source.store").write_bytes(base[STORE:])
    hes_lzma.decode(work / "source.store", work / "source.fat")
    paths = {n: "::EFI/UniXNU/" + ("" if n == "unixnu.toml" else "Payloads/") + n for n in FILES}
    for name, path in paths.items():
        run("mcopy", "-i", work / "source.fat", path, work / name)
    slim = seed(work)
    fat = work / "compact.fat"
    run("mformat", "-i", fat, "-F", "-C", "-T", "458752", "-c", "4",
        "-N", "0x53484e47", "-v", "HESESP", "::")
    for directory in ("::EFI", "::EFI/UniXNU", "::EFI/UniXNU/Payloads"):
        run("mmd", "-i", fat, directory)
    for name, path in paths.items():
        src = slim if name == "scratch-data.img" else work / name
        run("mcopy", "-i", fat, src, path)
        assert subprocess.check_output(["mtype", "-i", fat, path]) == src.read_bytes()
    return fat

def assemble(work, base, fat):
    packed = work / "packed"
    hes_lzma.encode(fat, packed, compact=True)
    run("bash", "hes/build-uefi.sh", env=dict(os.environ, HES_REV="113"))
    flags = ["-DHES_" + opt + "=1" for opt in ("DAILY", "BOOT_MENU", "COMPACT_MENU", "QUIET_BOOT")]
    run("clang", "--target=aarch64-none-elf", *flags, "-c", HERE / "hes-shim.S", "-o", work / "entry.o")
    run("ld.lld", "--image-base=0", "-Ttext=0", "--oformat=binary", work / "entry.o", "-o", work / "entry")
    fd = (FW / "FV/SILICIUM_UEFI.fd").read_bytes()
    assert fd[1 << 20:] == b"\xff" * (2 << 20) and fd[:0x6e000] == base[8192:8192+0x6e000]
    entry = (work / "entry").read_bytes()
    assert len(entry) == 4096 and entry[:16] == base[4096:4112] and entry[24:64] == base[4120:4160]
    boot = bytearray(base[:4096] + entry + fd[:1 << 20] + packed.read_bytes())
    struct.pack_into("<I", boot, 8, len(boot) - 4096)
    assert len(boot) == 40902656 and struct.unpack_from("<Q", boot, 4112)[0] == len(boot) - 4096
    image = work / "private/hes-d121/hes-w00-d121-debug-v4.img"
    image.parent.mkdir(parents=True)
    image.write_bytes(boot)
    run("xcrun", "clang", "-std=c11", "-O2", "-I", SDK, HERE.parent / "tests/packed_sdk.c",
        SDK / "LzmaDec.c", "-o", work / "sdk")
    run(work / "sdk", image, fat)
    hes_lzma.decode(packed, work / "check.fat")
    assert (work / "check.fat").read_bytes() == fat.read_bytes()
    run(PY, "-B", HERE / "test-shim-d88.py", cwd=work)
    run(PY, "-B", HERE / "test-daily-menu.py", FW, fat)
    run(PY, "-B", "-c", 'import pathlib, runpy, sys; sys.path.insert(0, "hes/scripts"); '
        'runpy.run_path("hes/scripts/test-high-ram.py")["validate_image"](pathlib.Path(sys.argv[1]).read_bytes(), True)', image)
    return image

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--keep", action="store_true")
    args = parser.parse_args()
    if not __debug__ or (PRIVATE / ".ufs-diag-lock").exists():
        raise SystemExit("Requires assertions and no concurrent firmware build")
    os.chdir(ROOT)
    os.umask(0o077)
    for key in list(os.environ):
        if key.startswith("HES_") or key in ("PYTHONOPTIMIZE", "CCC_OVERRIDE_OPTIONS"):
            del os.environ[key]
    profile = """D115 D116 D117 D118 D110 D111 D112 UFS_D47 D114 D126 D135 D136 D139 D153
        PASSIVE_RELEASE RAM_RETURN RAM_STATUS EXIT_RECORD JOINT_USB UFS_WIDE QUIET_BOOT
        DESKTOP DAILY BOOT_MENU COMPACT_MENU SYSTEM_ROOT ACTIVE_BATCH DATA_ROOT
        UFS_PIN_ROUTES PASSIVE_LINK PASSIVE_PACKAGE DPU GOODIX"""
    os.environ.update({"HES_" + name: "1" for name in profile.split()})
    os.environ.update(HES_REV="121", HES_PAGE_SIZE="4096", UNIXNU_PAGE_SIZE="4096",
                      PYTHONDONTWRITEBYTECODE="1",
                      PATH=f"{PRIVATE}/bin:/opt/homebrew/opt/llvm/bin:" + os.environ["PATH"])
    base = BASE.read_bytes()
    assert hashlib.sha256(base).hexdigest() == "9effb7d4137d6895e680dcc7d98f56b850353cd9b381ca532f775947ee722e04"
    with tempfile.TemporaryDirectory(dir=PRIVATE, prefix=".compact-menu.") as tmp:
        work = Path(tmp)
        image = assemble(work, base, make_fat(work, base))
        digest = hashlib.sha256(image.read_bytes()).hexdigest()
        print("Compact test passed offline", digest)
        if args.keep:
            out = Path(tempfile.mkdtemp(dir=PRIVATE, prefix="compact-menu."))
            name = "HES-39M-menu-unsigned.img"
            image.rename(out / name)
            (out / "SHA256SUMS").write_text(f"{digest}  {name}\n")
            print(out)

if __name__ == "__main__":
    main()
