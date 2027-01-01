"""Exercise the actual desktop UEFI selectors, template files and fail-closed anchors."""
import ast
import runpy
import sys
import tempfile
from pathlib import Path

import uefi
from prepare_sec112 import replace_once


def reject(fn, *args):
    try:
        fn(*args)
    except ValueError:
        return
    raise AssertionError(f'{fn.__name__} accepted an invalid input')


prepare = runpy.run_path(str(Path(__file__).with_name('prepare-uefi.py')))['prepare']
assert 'uefi.legacy' not in sys.modules
env = dict.fromkeys(('HES_DAILY', 'HES_UFS_D47', 'HES_D126', 'HES_D153'), '1')
assert uefi.validate_profile(env) == {126, 153}
for number in (45, 86, 92, 97, 124, 125, 127, 156, 181, 182, 243, 999):
    reject(uefi.validate_profile, {**env, f'HES_D{number}': '1'})
for conflict in ({'HES_UFS_D46': '1'}, {'HES_UFS_D47': '0'}):
    reject(uefi.validate_profile, {**env, **conflict})
assert uefi.validate_profile({'HES_D86': '1'}) == {86}
assert uefi.validate_profile({**env, 'HES_D243': '0'}) == {126, 153}
templates = set()
for src in uefi.TEMPLATES.parent.glob('*.py'):
    for node in ast.walk(ast.parse(src.read_text())):
        if isinstance(node, ast.Call) and getattr(node.func, 'id', '') == 'fragment':
            name = ast.literal_eval(node.args[0])
            assert Path(name).name == name and uefi.fragment(name).strip()
            templates.add(name)
assert templates == {p.name for p in uefi.TEMPLATES.glob('*')} and len(templates) == 20
with tempfile.TemporaryDirectory() as d:
    path = Path(d) / 'Sec.c'
    path.write_text('abc def abc')
    for anchor in ('abc', 'xyz', ''):
        reject(replace_once, path, anchor, 'x')
        assert path.read_text() == 'abc def abc'
    replace_once(path, 'def', 'z')
    assert path.read_text() == 'abc z abc'
print('HES UEFI: 20 templates, desktop/probe separation and missing/duplicate anchor rejection OK')
