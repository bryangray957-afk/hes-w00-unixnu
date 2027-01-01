"""Keep the local HES LPI handler when staging the ArmCpu interrupt drain guard."""
from pathlib import Path
import json
import os
import subprocess
import sys

def platform(body):
    # Also accept a previously prepared component with the old HES patch.
    # Rebuild the final unit from the translated DT address used by IOMemory.
    if 'pa[q] = 0x17080000ull + offset;' in body:
        for old,new in (
            ('static uint64_t gFramesSize = 0;', 'static uint64_t gFramesSize = 0, gFramesPhysical = 0;'),
            ('  gFramesSize = redistSize;', '  gFramesPhysical = bus[1] + regions[2] - bus[0];\n  gFramesSize = redistSize;'),
            ('!gFrames || gFramesSize != 0x200000', '!gFrames || !gFramesPhysical || (gFramesPhysical & 65535) ||\n      gFramesPhysical > (1ull << 48) - 0x200000 || gFramesSize != 0x200000'),
            ('pa[q] = 0x17080000ull + offset;', 'pa[q] = gFramesPhysical + offset;')):
            if body.count(old)!=1:raise ValueError('ArmCpu GIC address anchor')
            body=body.replace(old,new)
    marker='// HES D223 diagnostic:'
    if marker in body:
        start=body.index(marker)
        end=body.index('\n}',body.index('extern "C" unsigned hes_gic_test223 (void)',start))+2
        body=body[:start].rstrip()+'\n'+body[end:].lstrip('\n')
    share=body[body.index('extern "C" IOReturn armcpu_spi_share ('):]
    if ('intid < 32 || intid >= 1020' not in share[:share.index('gSpiOwner[intid]')] or
        'gFramesPhysical = bus[1] + regions[2] - bus[0]' not in body or
        'pa[q] = gFramesPhysical + offset;' not in body or 'hes_gic_test223' in body):
        raise ValueError('ArmCpu GIC registration contract')
    return body

def stage(body,c4=False):
    body=platform(body)
    def one(a,b):
        nonlocal body
        if body.count(a)!=1:
            raise ValueError('ArmCpu IRQ anchor '+a)
        body=body.replace(a,b)
    if 'gHesLpiHandler' not in body or 'kIpiSpiBase = 1004;' not in body:
        raise ValueError('expected HES ArmCpu interrupt allocation')
    one('#include "ArmCpuSleep.h"', '#include "ArmCpuSleep.h"\n#include "HesIrqDrain.h"')
    one('volatile uint32_t armcpu_irq_drain_most = 0;', '''volatile uint32_t armcpu_irq_drain_most = 0;
// Count masked levels, last INTID, bounded returns, final INTID,
// long (>128) device drains and the largest observed burst.
uint32_t hes_irq_drain[6] = {};''')
    one('void ArmCpu::interrupt (void)\n{\n  unsigned drained=0;', '''void ArmCpu::interrupt (void)
{
  HesIrqDrain guard{};
  uint32_t last = 0;
  unsigned drained=0;''')
    one('    armcpu_irq_id=static_cast<uint32_t>(id & 0xffffff);',
        '''    last=static_cast<uint32_t>(id & 0xffffff);
    armcpu_irq_id=last;''')
    one('    armcpu_irq_phase=1;\n    uint64_t id;', '''    // Check before IAR. Every accepted interrupt has already had its EOI,
    // including the early-continue path for LPIs 8192 and 8193.
    if (drained >= HesIrqDrain::limit) {
      __atomic_store_n (&hes_irq_drain[3], last, __ATOMIC_RELAXED);
      __atomic_fetch_add (&hes_irq_drain[2], 1u, __ATOMIC_RELEASE);
      armcpu_irq_phase = 0;
      break;
    }
    bool checkLevel = false;
    armcpu_irq_phase=1;
    uint64_t id;''')
    start=body.index('    // Only an interrupt that never stops coming',body.index('void ArmCpu::interrupt (void)'))
    end=body.index('    if ((id & 0xffffff) == 27)',start)
    if body[start:end].count('++drained;')!=1 or 'diagnosePower && drained>1000000' not in body[start:end]:
        raise ValueError('unexpected IRQ bound')
    body=body[:start]+'    ++drained;\n'+body[end:]
    one('      if (spiDispatch (intid)) {\n      } else if (intid >= 32', '''      if (spiDispatch (intid)) {
        checkLevel = guard.observe (intid);
      } else if (intid >= 32''')
    anchor='    armcpu_irq_phase=6;\n    __asm__ volatile ("msr icc_eoir1_el1, %0\\n\\tisb" :: "r" (id) : "memory");'
    one(anchor,anchor+'''
    if (checkLevel && HesIrqDrain::contain (gDist, static_cast<unsigned> (id & 0xffffff), read32, write32)) {
      __asm__ volatile ("dsb sy" ::: "memory");
      __atomic_store_n (&hes_irq_drain[1], static_cast<unsigned> (id & 0xffffff), __ATOMIC_RELAXED);
      __atomic_fetch_add (&hes_irq_drain[0], 1u, __ATOMIC_RELEASE);
    }''')
    one('  }\n}\n\nvoid ArmCpu::signalCPU (IOCPU *target)', '''  }
  if (drained > 128) {
    unsigned peak = __atomic_load_n (&hes_irq_drain[5], __ATOMIC_RELAXED);
    while (peak < drained && !__atomic_compare_exchange_n (&hes_irq_drain[5], &peak, drained,
           true, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
    __atomic_fetch_add (&hes_irq_drain[4], 1u, __ATOMIC_RELEASE);
  }
}

void ArmCpu::signalCPU (IOCPU *target)''')
    if c4:
        one('static const uint32_t kSgiPpiEnable = 1U | (1U << 27);',
            '#include "HesC4.h"\nstatic const uint32_t kSgiPpiEnable = hesc4::enables;')
        one('static uint64_t psciDebugNow (void *)',
            '#include "HesC4Arm.inc"\n\nstatic uint64_t psciDebugNow (void *)')
        one('    } else if ((id & 0xffffff) == 0) {',
            '''    } else if ((id & 0xffffff) == hesc4::sgi || (id & 0xffffff) == 0) {
      if ((id & 0xffffff) == hesc4::sgi) hesc4::received(slot);''')
        # All three senders, including the boot self-test and debugger.
        field='(1ULL << (aff & 0xff));'
        if body.count(field)!=3:raise ValueError('ArmCpu SGI send sites')
        body=body.replace(field,'(1ULL << (aff & 0xff)) | hesc4::sgiField;')
    return body

def build(tree,out,install=False):
    # Reuse this build's actual IOPlatformExpert ABI and flags. Do not
    # change the checkout, compile-command.json or the input driver file.
    src=tree/'drivers/ArmCpu/ArmCpu.cpp'
    arm=tree/'build/armcpu'
    recipe,=(tree/'build/xnu/ios-obj').glob('*/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json')
    cwd=json.loads(recipe.read_text().strip().rstrip(','))['directory']
    cmd=json.loads((arm/'compile-command.json').read_text())
    out.mkdir(parents=True,exist_ok=True)
    unit=out/'ArmCpu.cpp'
    unit.write_text(stage(src.read_text(),os.getenv('HES_C4')=='1'))
    obj=out/'ArmCpu.o'
    cmd[cmd.index(str(src))]=str(unit)
    cmd[cmd.index(str(arm/'ArmCpu.o'))]=str(obj)
    cmd+=['-I',str(src.parent),'-I',str(Path(__file__).resolve().parents[1]/'package')]
    subprocess.run(cmd,cwd=cwd,check=True)
    sys.path.insert(0,str(tree/'scripts'))
    from kernel_target import check_object
    check_object(obj.read_bytes(),'ArmCpu')
    if install:
        archive=arm/'libArmCpu.a'
        parts=subprocess.check_output(['xcrun','ar','-t',archive],text=True).splitlines()
        if [p for p in parts if not p.startswith('__.SYMDEF')]!=['ArmCpu.o']:
            raise ValueError('stage ArmCpu before other archives are merged')
        staged=out/'libArmCpu.a'
        staged.unlink(missing_ok=True)
        subprocess.run(['xcrun','ar','rcs',staged,obj],check=True)
        os.replace(staged,archive)
    print('HES ArmCpu IRQ drain guard, native timer, IPI and UFS LPIs compiled OK')

if __name__=='__main__' and os.getenv('HES_ALB_DAILY')=='1':
    tree=Path.cwd()
    build(tree,tree/'build/armcpu/hes-irq',True)
