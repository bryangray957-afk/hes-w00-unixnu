"""Compile the same XNU digest and kernel ARM64 compressor on the host."""
from pathlib import Path
import argparse,subprocess,tempfile
base=Path(__file__).resolve().parent
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--xnu',type=Path,default=base.parents[1]/'upstream/out/hes/macos-27.3-26C5035r/hes_macos/tree/.cache/xnu-work')
parser.add_argument('--timing',action='store_true')
args=parser.parse_args()
x=args.xnu.resolve(strict=True)
core=x/'osfmk/corecrypto'
parts=('ccdigest_init','ccdigest_update','ccdigest_final_64be','ccsha256_ltc_di',
       'ccsha256_initial_state','ccsha256_ltc_compress','ccsha256_K','cc_clear','cc_dit')
with tempfile.TemporaryDirectory(prefix='hes-root-digest-') as td:
    d=Path(td)
    (d/'corecrypto').symlink_to(x/'EXTERNAL_HEADERS/corecrypto',target_is_directory=True)
    flags=['-O3','-DCC_USE_ASM=0','-I',d,'-I',core]
    subprocess.run(['xcrun','clang','-c',*flags,*(core/(name+'.c') for name in parts)],cwd=d,check=True)
    subprocess.run(['xcrun','clang','-c','-DBUILDKERNEL=1','-x','assembler-with-cpp',
                    x/'osfmk/arm64/corecrypto/sha256_compress_arm64.s','-o',d/'sha.o'],check=True)
    subprocess.run(['xcrun','clang++','-std=c++17',*flags,base/'test-root-verify.cpp',
                    *d.glob('*.o'),'-o',d/'verify'],check=True)
    subprocess.run([d/'verify','--timing' if args.timing else '--verify'],check=True)
