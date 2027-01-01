"""Run upstream's hybrid GPU tests using the HES VM16K translation geometry."""
from pathlib import Path
import subprocess
import tempfile

here = Path(__file__).resolve().parent
root = here.parents[1] / 'upstream'
kit = root / 'drivers/Adreno740'
smmu = root / 'kits/ArmSmmu4K'
fixture = (kit / 'tests/test_hybrid_16k_4k.cpp').read_text()
start = fixture.index('    out->tcr = ')
end = fixture.index('    return kIOReturnSuccess;', start)
fixture = fixture[:start] + '''    out->tcr = 2ull << 30;
    out->sctlr = 1u;
    out->ttbr1 = 0x10001000ull;
    if (g_test_cpu_page == 16384) {
        CHECK(hesVm16kGeometry(*out, 16384));
        CHECK(!NativeAdrenoCpuGeometryMatches(*out, 16384));
    } else {
        CHECK(NativeAdrenoCpuGeometryMatches(*out, g_test_cpu_page));
    }
''' + fixture[end:]
probe = '''#include "HesVmPageGeometry.h"
static void verifyGeometry() {
    for (unsigned t0=0; t0<4; ++t0) for (unsigned t1=0; t1<4; ++t1)
    for (uint64_t map : {4096u, 16384u}) for (uint64_t page : {4096u, 16384u})
    for (uint64_t ttbr : {0u, 1u, 0x1002u, 0x1000u, 0x4001u})
    for (uint64_t mmu : {0u, 1u}) {
        const NativeAdrenoCpuState state{(uint64_t(t0)<<14)|(uint64_t(t1)<<30),
            0,ttbr,mmu,page,map};
        CHECK(hesVm16kGeometry(state, 16384) ==
            (t0==0 && t1==2 && map==16384 && page==16384 &&
             (ttbr==0x1000 || ttbr==0x4001) && mmu));
        CHECK(!hesVm16kGeometry(state, 4096));
    }
}
'''
fixture = fixture.replace('static size_t g_test_cpu_page', probe+'static size_t g_test_cpu_page')
entry = fixture.index('{', fixture.index('int main(')) + 1
fixture = fixture[:entry] + '\n    verifyGeometry();' + fixture[entry:]
with tempfile.TemporaryDirectory(prefix='hes-adreno-vm16k-') as folder:
    tmp = Path(folder)
    for h in ('IOKit/IOTypes.h', 'IOKit/IOReturn.h', 'IOKit/IOBufferMemoryDescriptor.h',
              'IOKit/IOLib.h', 'kern/task.h'):
        (tmp/h).parent.mkdir(parents=True, exist_ok=True)
        (tmp/h).write_text('#include "XnuMemoryFixture.h"\n')
    objects = []
    for part in ('Context', 'Program', 'Live', 'Streams', 'Mmio'):
        obj = tmp/(part+'.o')
        subprocess.run(['xcrun','clang','-std=c11','-O1','-c',smmu/('ArmSmmu4K'+part+'.c'),
                        '-o',obj],check=True)
        objects.append(obj)
    (tmp/'test.cpp').write_text(fixture)
    subprocess.run(['xcrun','clang++','-std=c++23','-O1','-I',tmp,'-I',here,
                    '-I',kit/'tests','-I',kit,'-I',smmu,'-I',root/'kits/AdrenoPM4',
                    tmp/'test.cpp',kit/'tests/HostKernelHooks.cpp',
                    kit/'NativeAdrenoMemory.cpp',kit/'NativeAdrenoSmmuMemory.cpp',
                    kit/'NativeAdrenoVm.cpp',*objects,'-o',tmp/'test'], check=True)
    subprocess.run([tmp/'test'],check=True)
