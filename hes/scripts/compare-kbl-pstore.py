"""Compare two local collect-kbl-pstore.sh snapshots without printing log data."""
import argparse
import hashlib
from pathlib import Path
import re
from uuid import UUID


def snapshot(root):
    if not any(line.split()[1:3] == ['/sys/fs/pstore', 'pstore']
               for line in (root / 'mounts.txt').read_text().splitlines()):
        raise ValueError(f'{root}: missing pstore mount')
    boot = root / 'boot_id.txt'
    value = boot.read_text().strip() if boot.exists() else ''
    records = {}
    for name in (root / 'list.txt').read_text().splitlines():
        if re.fullmatch(r'[a-zA-Z0-9_]+-ramoops-[0-9]+(?:\.enc\.z)?', name):
            data = (root / name).read_bytes()
            records[name] = (len(data), hashlib.sha256(data).digest())
    ranges = set()
    for line in (root / 'iomem.txt').read_text().splitlines():
        m = re.match(r'\s*([0-9a-f]+)-([0-9a-f]+)\s*:\s*.*(?:ramoops|pstore)', line, re.I)
        if m:
            start, end = (int(x, 16) for x in m.groups())
            if end >= start and end:
                ranges.add(f'{start:#x}-{end:#x} ({end-start+1} bytes)')
    return UUID(value) if value else None, sorted(ranges), records


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('before', type=Path)
    parser.add_argument('after', type=Path)
    args = parser.parse_args()
    try:
        a, ra, old = snapshot(args.before)
        b, rb, new = snapshot(args.after)
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
    print('Boot IDs:', 'unknown' if not (a and b) else 'same' if a == b else 'different')
    for label, ranges, records in [('before', ra, old), ('after', rb, new)]:
        print(f'{label}: {len(records)} records, named ranges:', ', '.join(ranges) or 'unavailable')
    for name in sorted(old.keys() | new.keys()):
        if name not in old:
            state = 'added'
        elif name not in new:
            state = 'removed'
        else:
            state = 'unchanged' if old[name] == new[name] else 'changed'
        print(name, state, old[name][0] if name in old else '-', '->',
              new[name][0] if name in new else '-', 'bytes')


if __name__ == '__main__':
    main()
