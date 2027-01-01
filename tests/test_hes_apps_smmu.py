# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Exercise the production shared lock with IOKit substitutes on a host."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

STUB = r'''
#pragma once
#include <atomic>
#include <cassert>
#include <condition_variable>
#include <mutex>
struct IOLock { std::mutex mutex; };
inline std::atomic<unsigned> attempts{}, alive{}, freed{}, locked{}, peak{};
inline bool failAllocation, raceAllocation;
inline std::mutex gate;
inline std::condition_variable ready;
inline unsigned arrived;
inline IOLock *IOLockAlloc() {
    ++attempts;
    if(failAllocation) return nullptr;
    auto *p=new IOLock; ++alive;
    if(raceAllocation) {
        std::unique_lock<std::mutex> guard(gate);
        ++arrived; ready.notify_all();
        ready.wait(guard, []{return arrived==8;});
    }
    return p;
}
inline void IOLockFree(IOLock *p) { --alive; ++freed; delete p; }
inline void IOLockLock(IOLock *p) {
    assert(p); p->mutex.lock();
    const unsigned active=++locked;
    assert(active==1); peak=active;
}
inline void IOLockUnlock(IOLock *p) {
    assert(p && locked.fetch_sub(1)==1); p->mutex.unlock();
}
'''

HARNESS = r'''
#include "HesAppsSmmu.h"
#include <IOKit/IOLocks.h>
#include <thread>
#include <type_traits>
#include <vector>
#include <cstdio>
static_assert(!std::is_copy_constructible<HesAppsSmmuGuard>::value);
static_assert(!std::is_copy_assignable<HesAppsSmmuGuard>::value);
static_assert(!std::is_move_constructible<HesAppsSmmuGuard>::value);
unsigned slots[8]{}, context[8]{}, generation;
void earlyReturn() { HesAppsSmmuGuard owner; assert(owner); }
int main(int argc,char **argv) {
    assert(argc==2);
    if(argv[1][0]=='f') {
        failAllocation=true;
        { HesAppsSmmuGuard owner; assert(!owner); }
        assert(attempts==1 && !alive && !locked);
        failAllocation=false;
        earlyReturn();
        assert(attempts==2 && alive==1 && !locked);
    } else { raceAllocation=true; }
    std::vector<std::thread> workers;
    for(unsigned client=0;client<8;++client) workers.emplace_back([client] {
        for(unsigned n=0;n<2000;++n) {
            HesAppsSmmuGuard owner; assert(owner);
            // Model snapshot -> free slot selection -> context publication.
            // Every client deliberately selects the same first vacant slot.
            unsigned slot=0; while(slot<8 && slots[slot]) ++slot;
            assert(slot<8);
            const auto before=generation;
            std::this_thread::yield();
            assert(before==generation && slots[slot]==0 && context[slot]==0);
            context[slot]=client+1; slots[slot]=client+1;
            std::this_thread::yield();
            assert(slots[slot]==client+1 && context[slot]==client+1);
            slots[slot]=context[slot]=0; ++generation;
        }
    });
    for(auto &worker:workers) worker.join();
    assert(generation==16000 && alive==1 && !locked && peak==1);
    for(unsigned i=0;i<8;++i) assert(!slots[i] && !context[i]);
    if(raceAllocation) assert(attempts==8 && freed==7);
    earlyReturn(); earlyReturn(); assert(!locked);
    puts("Shared Apps SMMU: allocation failure/retry, initialization race, RAII and serialized ownership passed.");
}
'''


@unittest.skipUnless(os.name == 'posix', 'requires POSIX compiler and sanitizers')
class AppsSmmuTests(unittest.TestCase):
    def test_production_lock(self):
        root = Path(__file__).resolve().parents[1]
        source = root / 'package/BaldurMacos27Services'
        with tempfile.TemporaryDirectory(prefix='hes-apps-smmu-') as temp:
            out = Path(temp)
            (out / 'IOKit').mkdir()
            (out / 'IOKit/IOLocks.h').write_text(STUB)
            (out / 'test.cpp').write_text(HARNESS)
            exe = out / 'test'
            command = [*shlex.split(os.environ.get('CXX', 'g++')), '-std=c++17',
                       '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-pthread',
                       '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                       '-I', str(out), '-I', str(source), str(out / 'test.cpp'),
                       str(source / 'HesAppsSmmu.cpp'), '-o', str(exe)]
            subprocess.run(command, check=True, capture_output=True, text=True)
            for mode in ('failure', 'race'):
                with self.subTest(mode=mode):
                    result = subprocess.run([str(exe), mode], capture_output=True,
                                            text=True, timeout=30)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()
