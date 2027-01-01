# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Execute the real retained claim registry with the real shared mutex."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest
from test_hes_apps_smmu import STUB

HARNESS = r'''
#include "HesAppsSmmu.h"
#include <IOKit/IOLocks.h>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>
using Client=HesAppsSmmuClient;
using State=HesAppsSmmuClaimState;
hes_apps_smmu_resources resources(unsigned n) {
    hes_apps_smmu_resources r{};
    r.streams[n/64]=1ULL<<(n%64);
    r.banks[n/64]=1ULL<<(n%64);
    r.asids[(n+128)/64]=1ULL<<((n+128)%64);
    return r;
}
State state(HesAppsSmmuGuard &g,Client client) {
    State s=State::Quarantined;assert(g.state(client,&s));return s;
}
void basic() {
    HesAppsSmmuGuard g;assert(g);
    hes_apps_smmu_resources empty{},snap=resources(127);
    assert(g.snapshot(&snap) && !memcmp(&snap,&empty,sizeof(snap)));
    const auto r=resources(127);
    assert(!g.begin(Client::Touch) && !g.activate(Client::Touch));
    assert(!g.cancel(Client::Touch) && !g.retire(Client::Touch) && !g.quarantine(Client::Touch));
    assert(!g.claim(Client::Touch,empty));
    assert(g.claim(Client::Touch,r) && state(g,Client::Touch)==State::Claimed);
    assert(!g.claim(Client::Touch,r) && !g.claim(Client::Wifi,r));
    for(unsigned dimension=0;dimension<3;++dimension) {
        auto partial=resources(0);
        if(dimension==0) {partial.streams[0]=0;partial.streams[1]=r.streams[1];}
        if(dimension==1) {partial.banks[0]=0;partial.banks[1]=r.banks[1];}
        if(dimension==2) {partial.asids[2]=0;partial.asids[3]=r.asids[3];}
        assert(!g.claim(Client::Usb,partial));
    }
    assert(!g.activate(Client::Touch) && !g.retire(Client::Touch));
    assert(g.cancel(Client::Touch) && state(g,Client::Touch)==State::Free);
    assert(g.claim(Client::Touch,r) && g.begin(Client::Touch));
    assert(!g.cancel(Client::Touch) && !g.begin(Client::Touch));
    assert(g.retire(Client::Touch)); // simulated fully verified pre-DMA rollback
    assert(g.claim(Client::Touch,r) && g.begin(Client::Touch) && g.activate(Client::Touch));
    assert(!g.activate(Client::Touch) && !g.cancel(Client::Touch));
    assert(g.retire(Client::Touch) && g.snapshot(&snap) && !memcmp(&snap,&empty,sizeof(snap)));
    const auto invalid=static_cast<Client>(255);State before=State::Active;
    assert(!g.state(invalid,&before) && before==State::Active);
    assert(!g.claim(invalid,r) && !g.begin(invalid) && !g.activate(invalid));
    assert(!g.cancel(invalid) && !g.retire(invalid) && !g.quarantine(invalid));
    assert(!g.snapshot(nullptr) && !g.state(Client::Touch,nullptr));
}
void quarantine() {
    const auto r=resources(126);
    {HesAppsSmmuGuard g;assert(g.claim(Client::Wifi,r) && g.begin(Client::Wifi));}
    {HesAppsSmmuGuard g;
        assert(state(g,Client::Wifi)==State::Installing && g.quarantine(Client::Wifi));
    }
    {HesAppsSmmuGuard g;hes_apps_smmu_resources snap{};
        assert(state(g,Client::Wifi)==State::Quarantined && g.snapshot(&snap));
        assert(!memcmp(&snap,&r,sizeof(r)));
        assert(!g.claim(Client::Touch,r) && !g.claim(Client::Usb,r));
        assert(!g.cancel(Client::Wifi) && !g.retire(Client::Wifi));
        assert(!g.begin(Client::Wifi) && !g.activate(Client::Wifi));
        assert(g.quarantine(Client::Wifi));
    }
}
void denied() {
    failAllocation=true;HesAppsSmmuGuard g;assert(!g);
    auto snap=resources(0),before=snap;State s=State::Active;
    assert(!g.snapshot(&snap) && !memcmp(&snap,&before,sizeof(snap)));
    assert(!g.state(Client::Touch,&s) && s==State::Active);
    assert(!g.claim(Client::Touch,before) && !g.begin(Client::Touch) && !g.activate(Client::Touch));
    assert(!g.cancel(Client::Touch) && !g.retire(Client::Touch) && !g.quarantine(Client::Touch));
}
void competing() {
    {HesAppsSmmuGuard g;assert(g);}
    std::vector<std::thread> workers;
    for(unsigned id=0;id<3;++id)workers.emplace_back([id]{
        const auto client=static_cast<Client>(id);
        for(unsigned trial=0;trial<5000;++trial) {
            unsigned slot=3;
            {
                HesAppsSmmuGuard g;hes_apps_smmu_resources snap{};assert(g.snapshot(&snap));
                for(unsigned i=0;i<3;++i)if(!(snap.streams[0]&(1ULL<<i))) {slot=i;break;}
                assert(slot<3 && g.claim(client,resources(slot)) && g.begin(client));
            }
            std::this_thread::yield(); // claim survives releasing the table mutex
            {
                HesAppsSmmuGuard g;hes_apps_smmu_resources snap{};assert(g.snapshot(&snap));
                assert((snap.streams[0]&(1ULL<<slot)) && (snap.banks[0]&(1ULL<<slot)));
                assert((snap.asids[2]&(1ULL<<slot)) && g.activate(client) && g.retire(client));
            }
        }
    });
    for(auto &worker:workers)worker.join();
    HesAppsSmmuGuard g;hes_apps_smmu_resources snap{},empty{};
    assert(g.snapshot(&snap) && !memcmp(&snap,&empty,sizeof(snap)));
}
int main(int argc,char **argv) {
    assert(argc==2);
    if(argv[1][0]=='b')basic();
    if(argv[1][0]=='q')quarantine();
    if(argv[1][0]=='d')denied();
    if(argv[1][0]=='c')competing();
    puts("Apps SMMU claims: transitions, quarantine, conflicts, denied lock and 15000 competing lifetimes passed.");
}
'''


@unittest.skipUnless(os.name == 'posix', 'requires POSIX compiler and sanitizers')
class AppsSmmuClaimTests(unittest.TestCase):
    def test_production_registry_and_mutex(self):
        source = Path(__file__).resolve().parents[1] / 'package/BaldurMacos27Services'
        with tempfile.TemporaryDirectory(prefix='hes-smmu-claims-') as temp:
            out = Path(temp)
            (out / 'IOKit').mkdir()
            (out / 'IOKit/IOLocks.h').write_text(STUB)
            (out / 'test.cpp').write_text(HARNESS)
            exe = out / 'test'
            command = [*shlex.split(os.environ.get('CXX', 'g++')), '-std=c++17',
                       '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-pthread',
                       '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                       '-I', str(out), '-I', str(source), str(out / 'test.cpp'),
                       str(source / 'HesAppsSmmu.cpp'), str(source / 'HesAppsSmmuClaims.cpp'),
                       '-o', str(exe)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            for mode in ('basic', 'quarantine', 'denied', 'competing'):
                with self.subTest(mode=mode):
                    result = subprocess.run([str(exe), mode], capture_output=True, text=True, timeout=30)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()
