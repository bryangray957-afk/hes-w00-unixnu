"""Exercise daily GPU transforms and HFI wake policy without a kernel build."""
from pathlib import Path
import os, re, subprocess, sys, tempfile
from unittest.mock import patch

root=Path(__file__).resolve().parents[2]
gpu=root/'hes/gpu'
adreno=root/'upstream/drivers/Adreno740'
sys.path.insert(0,str(gpu))
import deferred, fast_submit, scanout, pipeline
from hes_metal_submit import desktop_version

# Reject inconsistent profiles before spending time on a kernel build.
features={'HES_WS_OVERLAP':'1','HES_GPU_PIPELINE':'1'}
for version,switch in enumerate(('CLIENT_PRESENT','WS_FENCE','TILE_BOUNDS','UI_PASSES',
                                 'SLICE_FENCE','PASS_CHAIN','WIDE_PASSES','TURNIP_PASSES','PASS_COST','TILE_ORDER','FETCH_RUNS','ORDERED_PREFIX','SINGLE_RESET','PARALLEL_RESET','READY_TEXTURES','DESKTOP_POOL'),16):
    features['HES_'+switch]='1'
    assert desktop_version(features)==str(version)
try:
    desktop_version({**features,'HES_PASS_CHAIN':'0'})
except ValueError:
    pass
else:
    raise AssertionError('wide FP16 routing without cache layout support')

vm=fast_submit.vm(scanout.instrument_vm((adreno/'NativeAdrenoVm.cpp').read_text()))
submit=fast_submit.submit((adreno/'NativeAdrenoSubmit.cpp').read_text())
profile=dict(HES_DAILY='1',HES_BALDUR_DESKTOP='1',HES_GUARDED_SCANOUT='1',
             HES_GMU_YIELD='0',HES_BALDUR_DVFS='0')
with patch.dict(os.environ,profile):
    client=deferred.instrument_submit(submit)
    assert client.index('publishMappedScoped(&pending_manifest_,is_ws)') < client.index('const bool hesClient=')
    assert client.index('const bool hesClient=') < client.index('status=preemption()?target->submitFramed(')
    assert client.index('hesGmuPlanAsync(0)') < client.index('if(!status && hesClient && hesGmuPending())')
    for key in profile:
        with patch.dict(os.environ,{key:str(1-int(profile[key]))}):
            assert 'hesClient' not in deferred.instrument_submit(submit)
checked=pipeline.vm(vm)
assert 'comparison.observe(mode())' in checked
assert 'return hesFind(handle);' in checked and '!(m->work&WorkAny)?m:nullptr' not in checked
assert checked.index('comparison.observe(mode())')<checked.index('HesPipelinePolicy::privateGrowth(')
assert vm.count('byHandle.first(m.handle)')==vm.count('byHandle.next(ei)')==3
assert 'obs3AuditComplete(' not in vm+submit
assert all(name in vm for name in ('obs3AuditSubmit(', 'obs3MergeEntry(', 'alias_degraded_',
                                   'AliasSelf','alias_edges_count_', 'hesScanout.writer('))
publish=deferred.fence_probe((adreno/'NativeAdrenoPublish.cpp').read_text(),False,True)
assert 'fencePending(poll.fence,began,waited,!connection->kernel_ && !wake?timeout_us:0,hesNapped)' in publish
probe=publish[publish.index('static bool fencePending('):]
probe=probe[:probe.index('\n}')+2]
abi=(adreno/'NativeAdrenoABI.h').read_text()
limit=re.search(r'NativeAdrenoAbiMaxManifestFlexAccesses\s*=\s*\d+',abi)[0]
header=(adreno/'NativeAdrenoVm.h').read_text()
decl=header[header.index('struct NativeAdrenoManifestEntry {'):header.index('static_assert(__is_trivially_copyable(NativeAdrenoSubmitManifest)')]
with tempfile.TemporaryDirectory() as td:
    work=Path(td)
    (work/'manifest.inc').write_text('enum { '+limit+' };\n'+decl)
    native=(adreno/'NativeAdrenoGlobalImportIndex.h').read_text()
    (work/'import-index.inc').write_text(native[native.index('class NativeAdrenoGlobalImportIndex final'):native.rindex('#endif')])
    (work/'probe.inc').write_text(probe)
    subprocess.run([os.getenv('CXX','clang++'),'-std=c++17','-O2','-Wall','-Wextra','-Werror','-DHES_QUEUED_SCANOUT',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    '-I',work,'-I',gpu,'-I',adreno,root/'hes/tests/fast-submit.cpp','-o',work/'check'],check=True)
    subprocess.run([work/'check'],check=True)
    subprocess.run([os.getenv('CXX','clang++'),'-std=c++17','-O2','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    '-I',gpu,root/'hes/tests/ready-texture.cpp','-o',work/'ready'],check=True)
    subprocess.run([work/'ready'],check=True)
