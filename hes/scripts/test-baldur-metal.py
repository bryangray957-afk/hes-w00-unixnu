"""Run every enabled NativeMetal ObjC++ host case separately, keeping assertions active."""
import argparse
import importlib.util
import os
from pathlib import Path
import re
import resource
import subprocess
import sys


def suite(root):
    runner = root / 'tools/run_objc_tests.py'
    spec = importlib.util.spec_from_file_location('nm_host_tests', runner)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    source = (root/'objc/NativeAdrenoMetalV2/tests/nmv2_objc_runtime_test.mm').read_text()
    main = source.split('int main() {', 1)[1]
    # Only the two known, non-nested AIR guards are safe to evaluate here.
    main = re.sub(r'^#if !defined\(NM_V2_NO_AIR_COMPILER\)\n([^#]*)^#endif$',
                  r'\1' if os.environ.get('NM_MESA_BUILD') else '', main, flags=re.M)
    if '#' in main:
        raise RuntimeError('check for new conditionally compiled tests')
    cases = re.findall(r'NMV2_RUN_TEST\((\w+),', main)
    assert len(cases) >= 50 and len(cases) == len(set(cases))
    run, results = m.run, {}
    def run_each(cmd, **kwargs):
        if len(cmd) != 1 or Path(cmd[0]).name != 'nmv2_objc_runtime_test':
            return run(cmd, **kwargs)
        for name in cases:
            assert [n for n in cases if name in n] == [name], 'ambiguous filter ' + name
            env=dict(os.environ, NMV2_OBJC_TEST_FILTER=name)
            if name=='test_hes_bgra_layout':
                env['NATIVE_METAL_DISABLE_UBWC']='1'
            p = subprocess.run(cmd, env=env,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=100)
            out = p.stdout.decode(errors='replace')
            if p.returncode or 'ALL NMV2 OBJC++ HOST RUNTIME TESTS PASSED' not in out:
                lines = [line for line in out.splitlines() if 'Assertion failed' in line]
                sig = re.sub(r'line \d+', 'line #', lines[-1]) if lines else 'unknown'
                results[name] = (p.returncode, sig)
                print(name, p.returncode, sig[:240], flush=True)
            else:
                results[name] = None
    m.run = run_each
    old = sys.argv
    sys.argv = [str(runner)]
    try:
        if m.main() or set(results) != set(cases):
            raise RuntimeError('incomplete host suite')
    finally:
        sys.argv = old
    print(root.parent.name, len(cases), 'cases,', sum(x is not None for x in results.values()), 'failed', flush=True)
    return results


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('source', type=Path)
    ap.add_argument('--control', type=Path)
    args = ap.parse_args()
    resource.setrlimit(resource.RLIMIT_CORE, (0,0))
    control = suite(args.control.resolve()) if args.control else {}
    trial = suite(args.source.resolve())
    assert {'test_baldur_block_level_copy','test_baldur_nocopy_texture_usage'} <= trial.keys()
    for name, fail in trial.items():
        if fail and fail == control.get(name) and fail[1] != 'unknown':
            print('Matching control failure:', name)
        elif fail:
            raise SystemExit('Unexpected failure: '+name)
    if control.keys() - trial.keys():
        raise SystemExit('trial dropped tests')
