# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Run the complete production Board worker with RAM peripherals.

The actual boot parsing, worker loop, thermal sweep, persistent adapter,
INT_RT_STS tach, serialized gate and independent shutdown thread run here.
The host has no physical mappings or connected-device code.
"""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class AutomaticBoardTests(unittest.TestCase):
    def test_production_worker_and_shutdown(self):
        with tempfile.TemporaryDirectory(prefix='hes-fan-board-') as folder:
            tmp = Path(folder)
            for name in ('IOKit/IODeviceMemory.h', 'IOKit/IOLib.h', 'IOKit/IOLocks.h',
                         'kern/clock.h', 'kern/sched_prim.h', 'kern/thread.h',
                         'mach/mach_time.h', 'pexpert/pexpert.h'):
                path = tmp / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text('#include "common.h"\n')
            flags = ['-O1', '-g', '-Wall', '-Wextra', '-Werror',
                     '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                     '-fno-pie', '-ffunction-sections', '-fdata-sections']
            includes = ['-I' + str(tmp), '-Itests/fan_board_host',
                        '-Ipackage/HesPower', '-Ipackage/HesSpmi']
            objects = []
            for name in ('HesFanHwProto', 'HesFanTrialProto', 'HesFanProto',
                         'HesPowerProto', 'HesBatteryOcv', 'HesSoccpGlink', 'HesSpmiProto'):
                obj = tmp / (name + '.o')
                package = 'HesSpmi' if name == 'HesSpmiProto' else 'HesPower'
                subprocess.run(['gcc', '-std=c11', *flags, *includes, '-c',
                    'package/' + package + '/' + name + '.c', '-o', str(obj)],
                    cwd=ROOT, check=True)
                objects.append(str(obj))
            binary = tmp / 'automatic-board'
            subprocess.run(['g++', '-std=c++17', *flags, *includes,
                '-Wno-address', '-Wno-attributes', 'tests/fan_board_host/automatic.cpp',
                *objects, '-pthread', '-no-pie', '-Wl,--gc-sections', '-o', str(binary)],
                cwd=ROOT, check=True)
            for mode in range(13):
                with self.subTest(mode=mode):
                    subprocess.run([str(binary), str(mode)], cwd=ROOT, check=True, timeout=15)


if __name__ == '__main__':
    unittest.main()
