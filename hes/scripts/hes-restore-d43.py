"""Package the exact RestoreTrustCache paired with 26C5035r 141-22079-021.dmg."""
import hashlib
from pathlib import Path
import re
import struct
import subprocess
import sys

work = Path(sys.argv[1])
original = (work.parent / 'd25-work/restore.tc').read_bytes()
if hashlib.sha256(original).hexdigest() != 'a4f40c7897ae30aefdcce74a0444bd27918dbe79eea0c5e244ce7c46d22634f0':
    raise SystemExit('Unexpected RestoreTrustCache IM4P')
module = original[23:]  # Verified IM4P rtsc octet string
version, uuid, count = struct.unpack_from('<I16sI', module)
if version != 1 or len(module) != 24 + 22 * count:
    raise SystemExit('Invalid restore cache dimensions')
entries = [module[i:i+22] for i in range(24, len(module), 22)]
hashes = [entry[:20] for entry in entries]
if hashes != sorted(set(hashes)):
    raise SystemExit('Bad restore cache order')
files = [p for p in (work/'stage').rglob('*') if not p.is_symlink() and p.is_file()]
if len(files) != 60 or work/"stage/usr/libexec/rc.temporaryDataVolume" not in files:
    raise SystemExit('Unexpected restore file set')
for path in files:
    subprocess.run(['codesign', '--verify', '--strict', path], check=True)
    details = subprocess.run(['codesign', '-dvvv', path], check=True, capture_output=True).stderr
    cdhash = bytes.fromhex(re.search(rb'^CDHash=(\w+)', details, re.M)[1].decode())
    if cdhash + bytes([2, 0]) not in entries:
        raise SystemExit(f'No SHA256 restore entry for {path}')
bundle = struct.pack('<II', 1, 8) + module
(work/'trust.bin').write_bytes(bundle)
print(f'RestoreTrustCache v{version}: {count} original entries, {len(files)} signatures verified', hashlib.sha256(bundle).hexdigest())
