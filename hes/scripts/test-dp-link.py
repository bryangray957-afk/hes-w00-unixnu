# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Replay the exact generated HES DP C worker on a fake MMIO/AUX bus."""
from pathlib import Path
import os, runpy, subprocess, tempfile

root=Path(__file__).resolve().parents[2]
d=root/'hes/dp'
tests=root/'hes/tests'
code=runpy.run_path(str(d/'build.py'))
s=code['link_source']()
s=s[:s.index('#include <sys/param.h>')]+'#include "dp-sim.h"\n'+s[s.index('/*\n * DP9 (01 Dec'):]
a=s.index('static inline uint32_t\nrd(vm_offset_t a)')
b=s.index('extern unsigned hes_dp_state(',a)
s=s[:a]+'''static uint32_t rd(vm_offset_t);
static void wr(vm_offset_t,uint32_t);
'''+s[b:]
s=s.replace('__asm__ volatile ("dmb ish" ::: "memory");','__atomic_thread_fence(__ATOMIC_SEQ_CST);')
s+='\n#include "dp-link.c"\n'
with tempfile.TemporaryDirectory(prefix="hes-dp.") as scratch:
    tmp=Path(scratch)
    c=tmp/'HesDp.c'
    c.write_text(s)
    cpp=tmp/'HesMonitor.cpp'
    cpp.write_text(code['monitor_source']())
    flags=['-O1','-g0','-fsanitize=address,undefined','-fno-sanitize-recover=all',
           '-fno-omit-frame-pointer','-I',str(d),'-I',str(root/'iceland/package/dp'),'-I',str(tests)]
    subprocess.run(['xcrun','clang','-std=gnu11',*flags,'-c',c,'-o',tmp/'c.o'],check=True)
    subprocess.run(['xcrun','clang++','-std=c++17','-Wall','-Wextra','-Werror',*flags,cpp,tests/'dp-scan.cpp',tmp/'c.o','-o',tmp/'dp'],check=True)
    subprocess.run([tmp/'dp'],check=True,timeout=20)
    if (root/'private/boot-input/boot_a.img').is_file():
        subprocess.run([os.environ.get('HES_UNICORN_PYTHON','/usr/bin/python3'),'-B',
                        tests/'dp-stock-pll.py',tmp/'dp'],check=True,timeout=30)
