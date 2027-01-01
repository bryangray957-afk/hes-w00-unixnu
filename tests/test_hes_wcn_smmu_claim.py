# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Actual Wi-Fi census/claim bridge and actual USB/touch exclusion planners."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest
from test_hes_apps_smmu import STUB

HARNESS = r'''
#include "HesWcn7850SmmuClaim.h"
#include "HesOwnedWifiArena.h"
#include "HesUsbHostProto.h"
#include "HesTouchProto.h"
#include <IOKit/IOLocks.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
uint32_t words[HES_WCN_SMMU_SIZE/4];
hes_wcn_smmu_census workspace;
unsigned reads,failAt;
bool read(void *,uint64_t pa,uint32_t *value) {
    assert(locked==1 && pa>=HES_WCN_SMMU_BASE && !(pa&3));
    const uint64_t off=pa-HES_WCN_SMMU_BASE;assert(off<=HES_WCN_SMMU_SIZE-4);
    if(++reads==failAt)return false;
    *value=words[off/4];return true;
}
bool write(void *,uint64_t,uint32_t){assert(!"claim must not write hardware");return false;}
const hes_wcn_pcie_io io{nullptr,read,write};
constexpr uint64_t ttbr=0x123450000ULL;
bool arenaReady=true;
unsigned arenaViews;
bool hes_wifi_owned_view(HesOwnedWifiView *out){
    ++arenaViews;
    if(!arenaReady)return false;
    *out=HesOwnedWifiView{};out->ttbr0=ttbr;return true;
}
using Client=HesAppsSmmuClient;
using State=HesAppsSmmuClaimState;
void fixture(){
    memset(words,0,sizeof(words));words[0x20/4]=0x48000008;
    words[0x24/4]=0x30010008;words[0x28/4]=0x1222;reads=failAt=0;
}
hes_apps_smmu_resources snapshot(HesAppsSmmuGuard &g){
    hes_apps_smmu_resources out{};assert(g.snapshot(&out));return out;
}
void claim(HesAppsSmmuGuard &g,Client client,unsigned stream,unsigned bank,unsigned asid){
    hes_apps_smmu_resources r{};r.streams[stream/64]=1ULL<<(stream%64);
    r.banks[bank/64]=1ULL<<(bank%64);r.asids[asid/64]=1ULL<<(asid%64);
    assert(g.claim(client,r) && g.begin(client) && g.activate(client));
}
void usb(HesAppsSmmuGuard &g,unsigned slot,unsigned bank){
    auto held=snapshot(g);struct hes_usb_smmu_plan p{};uint32_t banks[8]{};
    assert(hes_usb_smmu_plan_excluding(words[0],words[8],words[9],words[10],
        words+0x800/4,words+0xc00/4,8,banks,8,&held,&p));
    assert(p.slot==slot && p.bank==bank);claim(g,Client::Usb,p.slot,p.bank,0);
}
void touch(HesAppsSmmuGuard &g,unsigned stream,unsigned bank){
    auto held=snapshot(g);hes_touch_smmu_census c{};
    c.cr0=words[0];c.id0=words[8];c.id1=words[9];c.id2=words[10];
    memcpy(c.smr,words+0x800/4,8*4);memcpy(c.s2cr,words+0xc00/4,8*4);
    struct hes_touch_smmu_plan p{};
    assert(hes_touch_smmu_plan_excluding(&c,0xa3,&held,&p)==HES_TOUCH_SMMU_OK);
    assert(p.stream==stream && p.bank==bank);claim(g,Client::Touch,p.stream,p.bank,0xa3);
}
int main(int argc,char **argv){
    assert(argc==2);unsigned mode=unsigned(atoi(argv[1]));fixture();
    if(mode==1)failAllocation=true;
    HesAppsSmmuGuard g;
    hes_wcn_smmu_plan p;memset(&p,0xa5,sizeof(p));const auto before=p;
    if(mode==1){assert(!g && !hes_wcn_smmu_claim(g,&io,&workspace,&p) && !reads && !arenaViews);return 0;}
    if(mode==2){
        assert(!hes_wcn_smmu_claim(g,nullptr,&workspace,&p));
        assert(!hes_wcn_smmu_claim(g,&io,nullptr,&p));
        assert(!hes_wcn_smmu_claim(g,&io,&workspace,nullptr));
        assert(!arenaViews);
        arenaReady=false;
        assert(!hes_wcn_smmu_claim(g,&io,&workspace,&p));
        assert(arenaViews==1 && !reads && !memcmp(&p,&before,sizeof(p)));return 0;
    }
    if(mode==3){
        hes_apps_smmu_resources r{};r.streams[0]=r.streams[1]=~0ULL;
        r.banks[0]=1;r.asids[0]=8;assert(g.claim(Client::Touch,r));
        assert(!hes_wcn_smmu_claim(g,&io,&workspace,&p) && !memcmp(&p,&before,sizeof(p)));
        auto held=snapshot(g);assert(!held.banks[1] && held.banks[0]==1);return 0;
    }
    if(mode==4){
        for(unsigned n=1;n<=20;++n){
            reads=0;failAt=n;assert(!hes_wcn_smmu_claim(g,&io,&workspace,&p));
            assert(reads==n && !memcmp(&p,&before,sizeof(p)));
            State s;assert(g.state(Client::Wifi,&s) && s==State::Free);
        }return 0;
    }
    if(mode==5){words[0x800/4]=0x80011400;
        assert(!hes_wcn_smmu_claim(g,&io,&workspace,&p) && !memcmp(&p,&before,sizeof(p)));return 0;
    }
    if(mode==7){usb(g,0,5);touch(g,1,1);}
    assert(hes_wcn_smmu_claim(g,&io,&workspace,&p));
    assert(p.stream[0]==(mode==7?2u:0u) && p.stream[1]==(mode==7?3u:1u));
    assert(p.reservation.context.bank==(mode==7?2u:1u));
    assert(p.reservation.context.asid==3 && p.reservation.context.ttbr0==ttbr);
    const unsigned beforeReads=reads;
    assert(!hes_wcn_smmu_claim(g,&io,&workspace,&p) && reads==beforeReads);
    if(mode==6){usb(g,2,5);touch(g,3,2);}
    assert(g.begin(Client::Wifi));
    if(mode==8){
        assert(g.quarantine(Client::Wifi) && !g.cancel(Client::Wifi) && !g.retire(Client::Wifi));
        assert(!hes_wcn_smmu_claim(g,&io,&workspace,&p) && reads==beforeReads);
    }else{assert(g.activate(Client::Wifi) && g.retire(Client::Wifi));}
    puts("WCN SMMU claim: lock-held census and cross-client exclusions passed (no hardware writes).");
}
'''


@unittest.skipUnless(os.name == 'posix', 'requires POSIX compiler and sanitizers')
class WcnSmmuClaimTests(unittest.TestCase):
    def test_production_claim_bridge_and_three_client_planners(self):
        root = Path(__file__).resolve().parents[1]
        radio = root / 'package/HesWireless'
        shared = root / 'package/BaldurMacos27Services'
        with tempfile.TemporaryDirectory(prefix='hes-wcn-claim-') as temp:
            out = Path(temp)
            (out / 'IOKit').mkdir()
            (out / 'IOKit/IOLocks.h').write_text(STUB)
            (out / 'test.cpp').write_text(HARNESS)
            flags = ['-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                     '-fno-omit-frame-pointer', '-I', str(out), '-I', str(radio), '-I', str(shared),
                     '-I', str(root / 'package/HesUsbHost'), '-I', str(root / 'package/HesTouch')]
            paths = [radio / ('HesWcn7850' + unit + '.c') for unit in
                     ('SmmuPlan', 'StageProto', 'Proto', 'Fw', 'BtFw', 'Qmi', 'BtUart')]
            paths += [root / 'package/HesTouch/HesTouchProto.c',
                      root / 'package/HesUsbHost/HesUsbHostProto.c']
            objects = []
            for i, path in enumerate(paths):
                obj = out / (str(i) + '.o')
                self.run_command([*shlex.split(os.environ.get('CC', 'gcc')), '-std=c11',
                                  *flags, '-c', str(path), '-o', str(obj)])
                objects.append(str(obj))
            exe = out / 'test'
            self.run_command([*shlex.split(os.environ.get('CXX', 'g++')), '-std=c++17', *flags,
                              '-pthread', str(out / 'test.cpp'), *objects,
                              str(shared / 'HesAppsSmmu.cpp'), str(shared / 'HesAppsSmmuClaims.cpp'),
                              str(radio / 'HesWcn7850SmmuClaim.cpp'), '-o', str(exe)])
            for mode in range(9):
                with self.subTest(mode=mode):
                    self.run_command([str(exe), str(mode)])

    def run_command(self, command):
        result = subprocess.run(command, capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()
