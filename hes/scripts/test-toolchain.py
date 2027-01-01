"""Exercise host selection with a clean PATH and a conflicting private shim."""
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile

source=Path(__file__).with_name('hes-toolchain.sh')
settings=('HES_M6_SEED','HES_KERNELCACHE','HES_SYSTEM_TRUST','HES_D104_INPUT',
          'HES_SHIM_PYTHON','HES_APP_SEED')
with tempfile.TemporaryDirectory() as t:
    root=Path(t).resolve()/'workspace with spaces'
    setup=root/'hes/scripts'/source.name
    private=root/'private/bin'
    tools=root/'tools'
    llvm=root/'LLVM bin'
    for d in (setup.parent,private,tools,llvm):d.mkdir(parents=True)
    shutil.copyfile(source,setup)
    def stub(path,body):
        path.write_text('#!/bin/sh\n'+body+'\n')
        path.chmod(0o755)
    stub(tools/'uname','echo Linux')
    for name in ('xcrun','brew','xcode-select'):
        stub(tools/name,'touch '+shlex.quote(str(root/'darwin-probe'))+'; exit 1')
    stub(private/'python3','exit 7')
    stub(tools/'python3','exec '+shlex.quote(sys.executable)+' "$@"')
    env={'PATH':str(tools)+':/usr/bin:/bin','HOME':str(root),'HES_LLVM_BIN':str(llvm)}
    def run(ok=True,**opts):
        # Source twice as a caller and a nested build stage would.
        script='''set -eu
source "$1"
before=$PATH
source "$1"
test "$before" = "$PATH"
printf '%s\\n' "$CC" "$CXX" "$PYTHON" "$PATH" '''+' '.join('"$'+x+'"' for x in settings)
        r=subprocess.run(['bash','-c',script,'test',setup],cwd=root,
                         env={**env,**opts},text=True,capture_output=True)
        assert (r.returncode==0)==ok,(r.returncode,r.stderr,opts)
        assert not (root/'darwin-probe').exists()
        return r.stdout.splitlines()
    values=run()
    assert values[:3]==['clang','clang++',str(tools/'python3')]
    assert values[3].split(':').count(str(llvm))==1
    assert all(Path(p).is_absolute() and Path(p).is_relative_to(root) for p in values[4:])
    overrides={name:str(root/'personal inputs'/name) for name in settings}
    values=run(CC='cc1',CXX='cc2',PYTHON='python3',**overrides)
    assert values[:3]==['cc1','cc2',str(tools/'python3')] and values[4:]==list(overrides.values())
    for key in (*settings,'HES_LLVM_BIN'):run(False,**{key:'bad/relative'})
    run(False,PYTHON=str(private/'python3'))
    run(False,PYTHON='missing-interpreter')
    run(False,PYTHONOPTIMIZE='1')
print('HES toolchain: Linux selection, nested PATH, Python precedence, input overrides and rejection tests OK')
