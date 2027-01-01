"""Desktop staging must be complete, idempotent and independent of probe scripts."""
from pathlib import Path
import collections
import re
import subprocess
import sys
import tempfile
import hes_sources as src


def check_audit(root):
    """Keep each numbered finding and its board-local evidence in the export."""
    report = (root / 'AUDIT-61b17e2.md').read_text()
    rows = re.findall(r'^\| (P\d+-\d+) \| ([^|]+?) \| (.+?) \|$', report, re.M)
    expected = [f'P{level}-{n}' for level, count in enumerate((13, 38, 13))
                for n in range(1, count + 1)]
    assert [key for key, _, _ in rows] == expected
    counts = collections.Counter(status for _, status, _ in rows)
    assert set(counts) <= {'已改', '过渡', '不采纳'}
    for label in ('P0', 'P1', 'P2', '合计'):
        subset = collections.Counter(status for key, status, _ in rows
                                     if label == '合计' or key.startswith(label + '-'))
        values = [subset[k] for k in ('已改', '过渡', '不采纳')] + [sum(subset.values())]
        assert f'| {label} | ' + ' | '.join(map(str, values)) + ' |' in report
    for key, _, evidence in rows:
        links = re.findall(r'\]\(([^)]+)\)', evidence)
        assert links, key
        for link in links:
            if link.startswith(('https://', '../')):
                continue  # Reference trees are external dependencies.
            path = root / link.partition('#')[0]
            assert path.resolve().is_relative_to(root) and path.is_file(), (key, link)


def refuses(call, *args):
    try:
        call(*args)
    except (ValueError, FileExistsError):
        return
    raise AssertionError('invalid source stage accepted')


with tempfile.TemporaryDirectory() as folder:
    root = Path(folder).resolve() / 'hes'
    selected = src.stage(root)
    check_audit(root)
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
