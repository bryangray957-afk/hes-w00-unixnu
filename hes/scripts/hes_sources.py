"""Validate the active HES board inputs and stage a source-only desktop profile.

Historical probes stay in the development checkout. Never copy a complete
working directory (including hidden caches, device images or user data).
"""
import argparse
from pathlib import Path
import re
import shutil
import stat

BOARD = Path(__file__).resolve().parents[1]
SERIES = Path('patches/xnu')
SHELL = Path('configs/daily-shell.list')
TOOLS = Path('configs/daily-scripts.list')
CODE = frozenset('.h .inc .S .c .cpp .m .mm .py .rs .js .dts .dtsi .command .patch'.split())
DIRECTORIES = 'daily display dp dts gpu package patches/deps system tests ufs usb video'.split()
INDEX = '''board.toml board-daily.toml feeds.toml unixnu.lock gpu-firmware.sha256
    configs/hes_macos_defconfig live-reservations.csv reservations.csv proprietary-files.txt
    daily/Bluetooth-Info.plist daily/Device-Info.plist gpu/hes-profile.json extract.py layout.py panel.py reservations.py
    verify.py README.md PORT.md DRIVERS.md AUDIT-61b17e2.md patches/xnu/PATCHES.md'''.split()


def entries(directory, listing):
    """Only board-relative, unique, regular source paths in the named list."""
    paths = set()
    for row in (directory / listing).read_text().splitlines():
        value = row.strip()
        if not value or value.startswith('#'):
            continue
        name = Path(value)
        if (not re.fullmatch(r'[a-zA-Z0-9_-][\w ./-]*', value)
                or str(name) != value or any(p.startswith('.') for p in name.parts)
                or name in paths):
            raise ValueError(f'{listing}: duplicate or invalid path {value!r}')
        regular(directory, name)
        paths.add(name)
    if not paths:
        raise ValueError(f'{listing}: empty source list')
    return paths


def regular(root, path):
    p = root / path
    if p.resolve() != p or not p.is_file() or p.is_symlink():
        raise ValueError(f'{path}: expected a regular board source')


def patches(root):
    directory = root / SERIES
    active = entries(directory, 'series')
    other = ('series-20270101', 'series-d243', 'series-retired')
    archive = set()
    if any((directory / f).exists() for f in other):
        previous, diag, retired = (entries(directory, name) for name in other)
        if (active | previous) & (diag | retired) or diag & retired:
            raise ValueError('retired XNU probe in a build series')
        archive = previous | diag | retired
    if any(p.name.startswith(('hes-od-mkdir.', 'hes-d243-')) for p in active):
        raise ValueError('diagnostic XNU probe in daily series')
    tracked = active | archive
    actual = {p.relative_to(directory) for p in directory.rglob('*.patch')}
    if actual != tracked:
        raise ValueError(f'unclassified XNU patches: {sorted(actual ^ tracked)}')
    return {SERIES / 'series'} | {SERIES / p for p in active}


def files(root=BOARD):
    root = root.resolve()
    for item in (SHELL, TOOLS, SERIES / 'series'):
        regular(root, item)
    sources = {Path(p) for p in INDEX} | {SHELL, TOOLS} | patches(root)
    shell = entries(root, SHELL)
    tools = entries(root, TOOLS)
    for entry in shell:
        if entry.suffix != '.sh' and str(entry) != 'scripts/hes-usb':
            raise ValueError(f'unexpected shell input: {entry}')
        for ref in re.findall(r'\bhes/([a-zA-Z0-9_./-]+\.sh)\b', (root / entry).read_text()):
            if Path(ref) not in shell:
                raise ValueError(f'{entry}: missing shell dependency {ref}')
    for entry in tools:
        if entry.parts[0] != 'scripts' or entry.suffix not in CODE | {'.toml'}:
            raise ValueError(f'unexpected tool: {entry}')
    sources.update(shell | tools)
    for name in DIRECTORIES:
        for item in (root / name).rglob('*'):
            path = item.relative_to(root)
            if any(k.startswith('.') or k == '__pycache__' for k in path.parts):
                continue
            if item.is_symlink():
                raise ValueError(f'symlink in source directory: {path}')
            if item.is_file() and item.suffix in CODE:
                sources.add(path)
    for name in sources:
        regular(root, name)
    return sorted(sources)


def stage(destination, root=BOARD):
    root = root.resolve()
    destination = Path(destination).absolute()
    if destination.resolve().is_relative_to(root):
        raise ValueError('stage outside the source tree')
    selected = files(root)
    # A daily build allocates a fresh work directory before entering this
    # step. Refuse existing roots, including symlinks and stale checkouts.
    destination.mkdir(mode=0o700)
    try:
        for name in selected:
            src, dst = root / name, destination / name
            dst.parent.mkdir(parents=True, mode=0o700, exist_ok=True)
            shutil.copyfile(src, dst, follow_symlinks=False)
            if not stat.S_ISREG(dst.lstat().st_mode):
                raise ValueError(f'not a source file: {name}')
            dst.chmod(0o700 if src.stat().st_mode & 0o111 else 0o600)
        if files(destination) != selected:
            raise ValueError('incomplete desktop profile')
    except BaseException:
        shutil.rmtree(destination)
        raise
    return selected


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--export', type=Path, help='a new, non-existent HES directory')
    arg = parser.parse_args()
    result = stage(arg.export) if arg.export else files()
    print(f'HES desktop sources: {len(result)} files, '
          f'{sum(p.suffix == ".sh" for p in result)} shell scripts, '
          f'{sum(p.parent == SERIES and p.suffix == ".patch" for p in result)} XNU patches')
