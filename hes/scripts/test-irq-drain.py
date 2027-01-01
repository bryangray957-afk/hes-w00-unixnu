"""Run the actual staged ArmCpu interrupt loop against synthetic IAR and GICD."""
from pathlib import Path
import subprocess
import tempfile
from hes_arm_irq import stage

root=Path(__file__).resolve().parents[2]
src=stage((root/'upstream/drivers/ArmCpu/ArmCpu.cpp').read_text())
assert 'hes_gic_test223' not in src and '0x17080000ull' not in src
assert 'gFramesPhysical = bus[1] + regions[2] - bus[0]' in src
assert 'pa[q] = gFramesPhysical + offset' in src
start=src.index('void ArmCpu::interrupt (void)')
code=src[start:src.index('void ArmCpu::signalCPU (IOCPU *target)',start)]
for old,new,n in [
    ('__asm__ volatile ("mrs %0, icc_iar1_el1" : "=r" (id));','id=take();',1),
    (r'__asm__ volatile ("msr icc_eoir1_el1, %0\n\tisb" :: "r" (id) : "memory");','eoi(id);',2),
    ('__asm__ volatile ("dsb sy" ::: "memory");','++barriers;',1)]:
    assert code.count(old)==n
    code=code.replace(old,new)
with tempfile.TemporaryDirectory() as tmp:
    (Path(tmp)/'interrupt.inc').write_text(code)
    subprocess.run(['xcrun','clang++','-std=c++17','-O1','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    '-I'+tmp,root/'hes/tests/irq-drain.cpp','-o',tmp+'/irq'],check=True)
    subprocess.run([tmp+'/irq'],check=True)
