"""Exercise the built HES v31 stage and the texture-lifetime fixture off device."""
from pathlib import Path
import argparse
import inspect
import os
import subprocess
import shutil
import tempfile

import hes_metal
import hes_quartz

ROOT=Path(__file__).resolve().parents[2]

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--os-root',required=True,type=Path)
    args=parser.parse_args()
    quartz=hes_quartz.extract(args.os_root.resolve())
    # Every earlier cumulative variant is a prerequisite of desktop_pool.
    flags=dict.fromkeys(list(inspect.signature(hes_metal.stage).parameters)[1:],True)
    flags['quartz']=quartz
    assert flags['desktop_pool']
    with tempfile.TemporaryDirectory(prefix='hes-metal-host-') as tmp:
        work=Path(tmp)
        src=hes_metal.stage(work,**flags)
        # The IB must still be mapped to upload commands. Restrict the
        # mock to command buffers throughout submit, and count rejected
        # texture maps even if a subsequent retry would hide the failure.
        mock=src/'rust/backend-xnu-adreno/src/transport.rs'
        data=mock.read_text()
        for anchor,added in [
            ('    pub fail_map_cpu_view: bool,','''
    pub deny_view_from: usize,
    pub rejected_views: usize,'''),
            ('            fail_map_cpu_view: false,','''
            deny_view_from: usize::MAX,
            rejected_views: 0,'''),
        ]:
            assert data.count(anchor)==1
            data=data.replace(anchor,anchor+added)
        for anchor in ['            method::BO_CPU_MAP => {','        let &handle = self.tokens.get(&token).ok_or(']:
            assert data.count(anchor)==1
            pos=data.index(chr(10),data.index('let bo = self.bos.get_mut(',data.index(anchor)))
            data=data[:pos]+'''
        if bo.bytes>=self.deny_view_from {
            self.rejected_views+=1;
            return Err(XnuAdrenoError::InvalidBoHandle);
        }'''+data[pos:]
        mock.write_text(data)
        ffi=src/'rust/native-metal-v2-ffi/src/lib.rs'
        with ffi.open('a') as out:
            out.write('\n'+(ROOT/'hes/tests/desktop-texture.rs').read_text())
        cargo=shutil.which('cargo') or str(Path.home()/'.cargo/bin/cargo')
        env=dict(os.environ,CARGO_INCREMENTAL='0',CARGO_TARGET_DIR=str(work/'target'),CARGO_PROFILE_TEST_DEBUG='0')
        subprocess.run([cargo,'test','--offline','--lib','-q','-p','native-metal-v2-ffi',
                        '-p','backend-xnu-adreno','-p','metal-plan'],cwd=src,env=env,check=True)

if __name__=='__main__':
    main()
