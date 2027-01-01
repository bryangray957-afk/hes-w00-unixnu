"""Compile the actual generated HES fence predicate and wait loop with a model clock."""
import sys
import tempfile
import subprocess
from pathlib import Path

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root/'hes/gpu'))
import deferred

source = (root/'upstream/drivers/Adreno740/NativeAdrenoPublish.cpp').read_text()
disabled = deferred.fence_probe(source, False)
assert 'hes_gmu_yield_locked' not in disabled and 'hesWait.' not in disabled
source = deferred.fence_probe(source, True)
start = source.index('struct HesFenceWait {')
end = source.index('extern "C" { volatile uint32_t native_adreno_scanout_waits', start)
fn = source[start:end]
a = source.index('        NativeAdrenoAbiWaitFence poll{};', end)
b = source.index('        hesWait.publish();', a) + len('        hesWait.publish();')
fn += '''
static int waitLoop(const void *input,Connection *connection,bool hesWS){
    int method=6,status,lockWait=0;
    void *output=nullptr;
    size_t output_size=0;
''' + source[a:b] + '''
    return status;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    work=Path(tmp)
    (work/'wait-loop.inc').write_text(fn)
    subprocess.run(['xcrun','clang++','-std=c++17','-O2','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    '-I'+tmp,root/'hes/tests/gmu-wait.cpp','-o',work/'wait'],check=True)
    subprocess.run([work/'wait'],check=True)
    subprocess.run(['xcrun','clang++','-std=c++17','-O2','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    root/'hes/tests/hfi-irq.cpp','-o',work/'irq'],check=True)
    subprocess.run([work/'irq'],check=True)
