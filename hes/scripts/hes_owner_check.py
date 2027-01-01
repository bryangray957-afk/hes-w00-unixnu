"""Read back the HES SystemOS binding independently of the board generator.

The SHA-256 anchor is for page_hashes.py's verified 26C5035r table. Neither
board.toml nor owner-set.bin is a trust source for this check.
"""
import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile
import tomllib

from hes_persona_adt import parse

DOMAIN = b'VerifiedRoot.OwnerBootSet.v1\0'
ROOT = b'84581E99-85BE-4957-AC53-2947E887B3E4'
CACHE = b'6678E466-2F88-4C56-9408-DC7361BAA0BA'
PIN_BYTES = 266496
PIN_START = bytes.fromhex('0103ec93b79c61fa8b90abf53cc3b8b11532e03ae368f73e7332fa204c0fca42')
PIN_SHA = '29558902736bc4a1cde45130d3e378195fd56f41ff04721cab976e7d499755dc'
# ADT observed in the working H1yw8V release. A profile update must review
# the volume pair, the verified table and the XNU wire format together.
KNOWN = bytes.fromhex('d277663442244dae2b72df312fafba88236bd95cc1ffc7a5d104b44e1ca50c27'
                      '49aef5e6ce9f697e11923a70663bc9be')
MARKER = 'HES SystemOS owner set verified against packed kernel, roles 1 and 2, and selected ADT'

def wire(pins):
    # IOKitBSDInit.cpp native_owner_publish_boot_manifest hashes the two
    # individual uint8_t roles, each immediately before its digest.
    def volume(uuid):
        return hashlib.sha384(b'UniXNU.HES.PagePins.v1\0' + uuid + pins).digest()
    return DOMAIN + struct.pack('>B48sB48s', 1, volume(ROOT), 2, volume(CACHE))

def verify(kernel, chosen, owner=None):
    start = kernel.find(PIN_START)
    if start < 0 or kernel.find(PIN_START, start + 1) >= 0:
        raise ValueError('missing or ambiguous HES page pins')
    pins = kernel[start:start + PIN_BYTES]
    if len(pins) != PIN_BYTES or hashlib.sha256(pins).hexdigest() != PIN_SHA:
        raise ValueError('wrong HES root pin table')
    expected = wire(pins)
    if owner is not None and owner != expected:
        raise ValueError('HES owner set does not match XNU volume roles')
    if (chosen.get('owner-boot-manifest-domain') != DOMAIN or
            hashlib.sha384(expected).digest() != KNOWN or
            chosen.get('boot-manifest-hash') != KNOWN):
        raise ValueError('HES SystemOS owner manifest mismatch')
    return MARKER

def check_fat(fat):
    def read(name):
        return subprocess.check_output(['mtype', '-i', fat, '::EFI/UniXNU/' + name])
    config = tomllib.loads(read('unixnu.toml').decode())
    default, = [entry for entry in config['entry'] if entry['id'] == config['boot']['default']]
    if default['path'] != 'Payloads/kernel.macho':
        raise ValueError('unexpected daily boot target')
    name = default['path']
    return verify(read(name), parse(read(name + '.adt'))['chosen',])

def check_image(image):
    import hes_lzma
    with tempfile.TemporaryDirectory() as d:
        tmp = Path(d)
        with image.open('rb') as f:
            f.seek(0x102000)
            (tmp / 'packed').write_bytes(f.read())
        hes_lzma.decode(tmp / 'packed', tmp / 'fat')
        return check_fat(tmp / 'fat')

if __name__ == '__main__':
    import sys
    if len(sys.argv) != 2 or not __debug__:
        raise SystemExit('expected one HES daily Android boot image and assertions enabled')
    print(check_image(Path(sys.argv[1])))
