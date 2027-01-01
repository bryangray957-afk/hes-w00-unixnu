"""Replay both sides of the HES consolidation in an isolated Git object store."""
from pathlib import Path
import argparse
import hashlib
import json
import os
import subprocess
import tempfile


DIRECTORY = Path(__file__).resolve().parents[1] / 'patches/xnu'
COMMIT = 'ac9718fb1af618d5ce8678d0dc6e8a58f252216f'
BASELINE = 'a907e26f31ef14c13c4f789b21eb7a13c16c375f'


def require(condition, message):
    if not condition:
        raise ValueError(message)


def queue(name):
    paths = []
    for line in (DIRECTORY / name).read_text().splitlines():
        if not line or line.startswith('#'):
            continue
        item = DIRECTORY / line
        require(item.resolve().parent == DIRECTORY and item.is_file() and
                item.suffix == '.patch' and not item.is_symlink() and item not in paths, line)
        paths.append(item)
    return paths


def check(plan):
    require(plan['commit'] == COMMIT, 'unexpected XNU commit')
    old, current = queue('series-20270101'), queue('series')
    require(len(old) == 123 and len(current) >= 24, 'missing consolidation inputs')
    paths = []
    for item in plan['patches']:
        path = Path(item['path']).resolve()
        require(hashlib.sha256(path.read_bytes()).hexdigest() == item['sha256'],
                f'patch changed since build: {path.name}')
        paths.append(path)
    require(paths[172:] == current, 'not a matching daily build plan')
    env = {k: v for k, v in os.environ.items() if not k.startswith('GIT_')}
    env.update(LC_ALL='C', GIT_CONFIG_NOSYSTEM='1', GIT_CONFIG_GLOBAL=os.devnull,
               GIT_NO_LAZY_FETCH='1')

    def git(directory, *args):
        return subprocess.check_output(['git', '-C', directory, *args], env=env,
                                       text=True).strip()

    with tempfile.TemporaryDirectory() as work:
        git(work, 'init', '-q')
        env['GIT_ALTERNATE_OBJECT_DIRECTORIES'] = git(
            plan['source'], 'rev-parse', '--path-format=absolute', '--git-path', 'objects')

        def apply(tree, patches):
            git(work, 'read-tree', tree)
            for patch in patches:
                git(work, 'apply', '--cached', '--whitespace=nowarn', str(patch))
            return git(work, 'write-tree')

        shared = apply(COMMIT, paths[:172])
        before = apply(shared, old)
        after = apply(shared, current[:24])
        require(before == after == BASELINE, f'XNU consolidation mismatch: {before} {after}')
        print(f'XNU 172 shared + 123 archived == 24 consolidated: {after}')
        final = apply(after, current[24:])
        changed = git(work, 'diff', '--name-only', after, final).splitlines()
        tail=[p.name for p in current[24:]]
        expected=['hes-duration-guard.patch','hes-device-identity.patch','hes-early-serial.patch',
                  'hes-peripheral-events.patch']
        require(tail==expected[:len(tail)],'new HES patch needs a scope check')
        if len(tail)>=2:
            timed=apply(after,current[24:25])
            require(timed=='18ee2b12baf61739be85ba9cd5767c3ba3a9524f','unexpected duration tree')
            identity=apply(timed,current[25:26])
            require(identity=='61146c4829c4415f24a7d231b6096baf4e5bff57','unexpected YGn1MX tree')
            require(git(work,'diff','--name-only',timed,identity).splitlines()==[
                'bsd/kern/kern_mib.c','iokit/Kernel/IOPlatformExpert.cpp'],'unexpected identity delta')
            early=apply(identity,current[26:27])
            if len(tail)>=3:
                require(git(work,'diff','--name-only',identity,early)=='iokit/Kernel/IOPlatformExpert.cpp',
                        'serial change outside of platform expert')
            if len(tail)>=4:
                require(git(work,'diff','--name-only',early,final)=='bsd/dev/arm/systemcalls.c',
                        'event routing changed outside of log ring')
            print(f'Identity callback order tree: {early}')
        elif [p.name for p in current[24:]] == ['hes-duration-guard.patch']:
            require(changed == ['osfmk/arm/machine_routines_common.c',
                                'osfmk/arm/preemption_disable.c'], 'unexpected duration delta')
        print(f'Daily +{len(current) - 24}, {len(changed)} changed files: {final}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('inputs', type=Path, help='xnu-inputs.json from the matching full build')
    check(json.loads(parser.parse_args().inputs.read_text()))
