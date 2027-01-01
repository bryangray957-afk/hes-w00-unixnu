from pathlib import Path
import subprocess, tempfile, errno
here=Path(__file__).resolve().parent
with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp)
    exe=root/'test'
    subprocess.run(['xcrun','clang','-Wall','-Werror','-fsanitize=address,undefined','-I',here,'-x','c','-','-o',exe],input='#include "od-seed.h"\nint main(int n,char **v){return od_seed(v[1],v[2]);}',text=True,check=True)
    src=root/'source'
    dst=root/'Preferences'
    dst.mkdir()
    def run(): return subprocess.run([exe,src,dst]).returncode
    assert run()==errno.ENOENT
    src.write_bytes(b'example'*1024)
    od=dst/'OpenDirectory'
    od.symlink_to(root)
    assert run()!=0 and not (root/'Configurations').exists()
    od.unlink()
    assert run()==0
    config=od/'Configurations/Search.plist'
    assert config.read_bytes()==src.read_bytes() and config.stat().st_mode & 0o777==0o600
    config.write_bytes(b'custom')
    assert run()==errno.EEXIST and config.read_bytes()==b'custom'
    assert list(config.parent.iterdir())==[config]
print('OD atomic seed, permissions, no overwrite, missing source and symlink checks passed')
