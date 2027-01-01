"""Use the local 26C5035r QuartzCore AIR slice in HES NativeMetal."""
import hashlib
from pathlib import Path
import struct

ROOT = Path(__file__).resolve().parents[2]
REL = 'System/Library/Frameworks/QuartzCore.framework/Versions/A/Resources/default.metallib'
FILE_SHA = '0752419eaf1fa55490b9f2c42d22018fb02182c34bde13c1d5ef56c98bd2fad9'
AIR_SHA = '350dc2fab6c061b28be5ba601b5f4229c0ec462cec472537ea90c4213d68876e'
SIZE = 2786032
MAGIC = bytes.fromhex('4d544c4201800200090000811b000300f0822a0000000000')


def checked(data):
    if len(data) != SIZE or hashlib.sha256(data).hexdigest() != AIR_SHA:
        raise ValueError('Need the original 26C5035r QuartzCore AIR slice')
    return data


def extract(os_root):
    with (os_root / REL).open('rb') as f:
        if hashlib.file_digest(f, 'sha256').hexdigest() != FILE_SHA:
            raise ValueError('Unexpected QuartzCore framework')
        f.seek(0)
        magic, count = struct.unpack('>II', f.read(8))
        if magic != 0xcafebabe or not 0 < count <= 64:
            raise ValueError('Invalid QuartzCore FAT header')
        entries = list(struct.iter_unpack('>IIIII', f.read(20 * count)))
        offsets = [o for cpu, sub, o, size, _ in entries
                   if (cpu, sub, size) == (0x1000017, 13, SIZE)]
        if offsets != [432]:
            raise ValueError('Expected one air64 entry in QuartzCore')
        f.seek(offsets[0])
        return checked(f.read(SIZE))


def from_plugin(code):
    start = code.find(MAGIC)
    if start < 0 or code.find(MAGIC, start + 1) != -1:
        raise ValueError('Expected exactly one QuartzCore slice in NativeMetal')
    return checked(code[start:start+SIZE])


def overlay(before, *, desktop=False):
    import hes_baldur
    helper = (ROOT / 'hes/gpu/HesQuartzAir.inc').read_text()
    method = '- (id<MTLLibrary>)newLibraryWithURL:(NSURL *)url error:(NSError **)error {'
    read = '    NSData *data = [NSData dataWithContentsOfURL:url options:NSDataReadingMappedIfSafe error:error];'
    new = '''    if (NSData *air = hes_quartz_air(url)) {
        id<MTLLibrary> lib = [self _newLibraryFromMetallibNSData:air error:nil];
        if (lib) {
            if (error) *error = nil;
            return lib;
        }
    }
'''
    after = hes_baldur.replace(before, method, helper + '\n' + method)
    after = hes_baldur.replace(after, read, new + read)
    if not desktop:
        return after

    # Keep URL, direct file and bundle callers on exactly the same allowlist.
    # Do not turn unrelated default.metallib requests into QuartzCore loads.
    file_read = '    NSData *data = [NSData dataWithContentsOfFile:filepath options:NSDataReadingMappedIfSafe error:error];'
    file_air = '''    if ([filepath hasPrefix:@"/System/Library/Frameworks/QuartzCore.framework/"]) {
        NSURL *localURL = [NSURL fileURLWithPath:filepath isDirectory:NO];
        if ([filepath isEqualToString:localURL.path] && hes_quartz_air(localURL)) {
            return [self newLibraryWithURL:localURL error:error];
        }
    }
'''
    after = hes_baldur.replace(after, file_read, file_air + file_read)
    lookup = '    NSURL *url = [bundle URLForResource:@"default" withExtension:@"metallib"];'
    fallback = '''
    if (!url) {
        NSURL *candidate = [bundle.bundleURL URLByAppendingPathComponent:@"Resources/default.metallib"
                                                             isDirectory:NO];
        if (hes_quartz_air(candidate)) url = candidate;
    }'''
    return hes_baldur.replace(after, lookup, lookup + fallback)


def install(src, data, *, desktop=False):
    import hes_baldur
    checked(data)
    mm = src / hes_baldur.OBJC
    mm.write_text(overlay(mm.read_text(), desktop=desktop))
    # Keep platform bytes confined to the temporary, private build directory.
    table = [f'\\x{i:02x}' for i in range(256)]
    with mm.with_name('HesQuartzBytes.inc').open('w') as out:
        for i in range(0, len(data), 64):
            out.write('"' + ''.join(map(table.__getitem__, data[i:i+64])) + '"\n')
