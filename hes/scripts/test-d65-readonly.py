"""Exercise both shell jobs without allowing temporary file creation on macOS."""
from pathlib import Path
import subprocess
def run(rev):
    return subprocess.run(['/usr/bin/sandbox-exec','-p',
        '(version 1)(allow default)(deny file-write-create (require-not (subpath "/dev")))',
        '/bin/bash','--noprofile','--norc','-s'], env={'LC_ALL':'C','TMPDIR':'/tmp'},
        input=Path(f'hes/scripts/d{rev}-input.sh').read_bytes(),capture_output=True,timeout=12)
old=run(64)
assert old.returncode==1 and b'cannot create temp file' in old.stderr, old
for _ in range(3):
    new=run(65)
    assert new.returncode==0 and b'END ROWS 4 RC 0' in new.stdout and not new.stderr,new
print('D64 temporary file failure reproduced, D65 passed three times')
