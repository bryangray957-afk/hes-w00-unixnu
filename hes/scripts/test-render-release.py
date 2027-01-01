"""Replay the 26C5035r HES daily profiles after the build tree has been removed."""
from pathlib import Path
import argparse
import hashlib
import os
import runpy
import subprocess
import sys
import tempfile

from hes_external import M6_SUM, audit, boot_image

scripts=Path(__file__).resolve().parent
reference_sha='08eeff62a83c28f7b86c74a8fc066871c8fa62cdcd86e1e27bc17de4c7927bb8'
short_vote={
    'b6c0db8bc13999cbaca1b260ad2d76dc6a4572c1f251055fcc053a7d3c466f75',
    '49a0fd1d8d93ab295ef0e07049a9de77c4076f35611055e978ceabd75af1d7bc',
    'ec87fdbaf537d8a469687908f0da712c2e54e13aa5ca61285fcac3794f6950a6',
    '2dff518056b491cec28a8570857eb7f336c63ea4e41dbeed0567bd693594ec06',
}


def replay(directory, *, reference=False):
    boot=boot_image(directory/'release')
    digest=hashlib.sha256(boot.read_bytes()).hexdigest()
    print(directory.name,boot.name,digest,flush=True)
    if reference and digest!=reference_sha:
        raise ValueError('comparison requires the original xJ1Zsu image')
    if hashlib.sha256((directory/'external/hes-data.bin').read_bytes()).hexdigest()!=M6_SUM:
        raise ValueError('expected unchanged M6 external Data')
    with tempfile.TemporaryDirectory() as work:
        kernel=Path(work)/'kernel.macho'
        kernel.write_bytes(audit(directory,current=not reference,read_kernel=True))
        present=runpy.run_path(str(scripts/'test-fast-present-linked.py'))
        present['run'](kernel,reference=reference)
        if reference:return
        sys.stdout.flush()
        env=dict(os.environ,HES_EDGE_PRESENT='1',HES_FRAME_VOTE='1',
                 HES_FRAME_VOTE_V1='1' if digest in short_vote else '0')
        for case in ('refresh','intf','frame-sync','scanout','gmu-async','gmu-yield',
                     'ufs','cq','oryon','power-irq'):
            args=['--packed'] if case=='refresh' else []
            subprocess.run([sys.executable,'-B',scripts/f'test-{case}-linked.py',kernel,*args],
                           env=env,check=True)
        print(directory.name,'packed kernel checks passed',flush=True)


if __name__=='__main__':
    if not __debug__:raise SystemExit('requires assertions')
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--before',type=Path,help='original xJ1Zsu release parent')
    parser.add_argument('candidate',type=Path,nargs='+',help='release parent with GMU yield and frame voting')
    args=parser.parse_args()
    if args.before:replay(args.before,reference=True)
    for candidate in args.candidate:replay(candidate)
