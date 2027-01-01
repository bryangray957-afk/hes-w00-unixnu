"""ARM64 BCJ for HES compressed FAT blocks. Each block has its own origin."""
import ctypes
from functools import cache
import lzma
import struct

MAGIC = b'HESBCJA1'
FLAG = 1 << 31

@cache
def _filter(encode):
    library = ctypes.CDLL('/opt/homebrew/opt/xz/lib/liblzma.5.dylib')
    function = library.lzma_bcj_arm64_encode if encode else library.lzma_bcj_arm64_decode
    function.argtypes = (ctypes.c_uint32, ctypes.c_void_p, ctypes.c_size_t)
    function.restype = ctypes.c_size_t
    return function

def transform(data, *, encode):
    function = _filter(encode)
    work = bytearray(data)
    buffer = (ctypes.c_ubyte * len(work)).from_buffer(work)
    if function(0, buffer, len(work)) != len(work):
        raise ValueError('BCJ block needs a multiple of four bytes')
    return bytes(work)

# Winning LZMA properties for the pinned xfK3XM kernel and compact seed.
# Each value encodes (pb * 5 + lp) * 9 + lc. Reusing this measured profile
# avoids repeating the full parameter search for every offline rebuild.
_PROPS = ((65, 94, 93, 48, 4, 1, 4, 93, 56, 93, 109, 108, 109, 109)
          + (110,) * 15 + (93, 110, 109, 109, 4, 4, 4, 46, 93, 109, 2, 2, 93))

def compress_block(item):
    index, raw = item
    filtered = index == 0 or 13 <= index <= 28
    if filtered:
        raw = transform(raw, encode=True)
    if index < len(_PROPS):
        prop = _PROPS[index]
        mode = dict(id=lzma.FILTER_LZMA1, preset=6 | lzma.PRESET_EXTREME,
                    lc=prop % 9, lp=prop // 9 % 5, pb=prop // 45)
        stream = lzma.compress(raw, format=lzma.FORMAT_ALONE, filters=[mode])
    else:
        stream = lzma.compress(raw, format=lzma.FORMAT_ALONE, preset=6)
    return (FLAG if filtered else 0), stream[:5] + struct.pack('<Q', len(raw)) + stream[13:]
