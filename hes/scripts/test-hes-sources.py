"""Desktop staging must be complete, idempotent and independent of probe scripts."""
from pathlib import Path
import subprocess
import sys
import tempfile
import hes_sources as src


def refuses(call, *args):
    try:
        call(*args)
    except (ValueError, FileExistsError):
        return
    raise AssertionError('invalid source stage accepted')


with tempfile.TemporaryDirectory() as folder:
    root = Path(folder).resolve() / 'hes'
    selected = src.stage(root)
    assert {p.name for p in root.glob('build-d[0-9]*.sh')} == {'build-d121.sh'}
    assert not (root / 'scripts/uefi/legacy.py').exists()
    assert not (root / 'scripts/legacy').exists()
    assert not (root / src.SERIES / 'series-d243').exists()
    assert (root / 'scripts/prepare-uefi.py').is_file()
    for rel in selected:
        dst = root / rel
        assert dst.read_bytes() == (src.BOARD / rel).read_bytes() and not dst.is_symlink()
        assert not any(p.startswith('.') or p == '__pycache__' for p in rel.parts)
        assert rel.suffix not in ('.pyc', '.img', '.dmg', '.dbr', '.key', '.pem')
    for test in ('test-uefi.py', 'test-hes-hygiene.py'):
        subprocess.run([sys.executable, '-B', root / 'scripts' / test], cwd=folder, check=True)
    refuses(src.stage, root)
    refuses(src.stage, src.BOARD / 'nested')
    (root / 'scripts/device.key').write_bytes(b'fixture')
    (root / 'scripts/payload.img').write_bytes(b'fixture')
    assert src.files(root) == selected
    link = root / 'usb/alias.h'
    link.symlink_to(root / 'scripts/device.key')
    refuses(src.files, root)
    link.unlink()
    directory = root / src.SERIES
    fake = directory / 'hes-d243-trb.patch'
    fake.write_bytes(b'')
    refuses(src.files, root)
    listing = directory / 'series'
    original = listing.read_bytes()
    listing.write_bytes(original + b'hes-d243-trb.patch\n')
    refuses(src.files, root)
    fake.unlink()
    for bad in (b'../bad.patch\n', b'/absolute.patch\n', b'hes-edge.patch\n'):
        listing.write_bytes(original + bad)
        refuses(src.files, root)
    listing.write_bytes(original)
    assert src.files(root) == selected
    print(f'HES source-only desktop: {len(selected)} files, staged tests, archive isolation and invalid inputs OK')
