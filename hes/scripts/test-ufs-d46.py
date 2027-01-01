"""Offline HES board checks and simulated UFSHCI register reads."""
from pathlib import Path
import subprocess, tempfile

root = Path(__file__).resolve().parents[2]
def prop(node, key, fmt='-tx'):
    return subprocess.check_output(['fdtget', fmt, root/'private/live.dtb', node, key], text=True).strip()

hc = '/soc/ufshc@1d84000'
phy = '/soc/ufsphy_mem@1d80000'
assert prop('/rootparam','qcom,product_name','-ts') == 'HES-W00'
assert prop(hc,'reg').split()[:4] == ['0','1d84000','0','3000']
assert prop(hc,'interrupts') == '0 109 4'
assert prop(hc,'iommus').split()[1:] == ['60','0']
assert prop(hc,'phys') == prop(phy,'phandle')
assert prop(phy,'compatible','-ts') == 'qcom,ufs-phy-qmp-v4-canoe'
assert prop(phy,'reg') == '0 1d80000 0 2000'
probe = Path(__file__).with_name('hes-ufs-d46.inc').read_text()
code = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#define UINTN uintptr_t
#define UINT32 uint32_t
#define MAX_UINT32 UINT32_MAX
#define CONST const
#define DEBUG(args) logline args
#define logline(level, ...) printf(__VA_ARGS__)
static unsigned ver, reads, cfg;
static unsigned MmioRead32(uintptr_t a) {
    static const unsigned offsets[] = {8,0,0x34,0x30,0x300};
    assert(reads < 5 && a == 0x1d84000 + offsets[reads]);
    unsigned vals[] = {ver,0xd5c7031f,1,9,cfg};
    return vals[reads++];
}
static void sample(void)
''' + probe + '''
int main(void) {
    unsigned versions[] = {0,~0U,0x500,0x310,0x400,0x400};
    unsigned expected[] = {1,1,1,4,5,5};
    for(unsigned i=0;i<6;i++){
        reads=0; ver=versions[i]; cfg=i&1;
        sample();
        assert(reads==expected[i]);
    }
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/'simulate'
    subprocess.run(['clang','-Wall','-Werror','-x','c','-','-o',exe], input=code, text=True, check=True)
    lines = subprocess.check_output([exe],text=True).splitlines()
    assert lines[-3].endswith('MCQ 0') and lines[-1].endswith('MCQ 1')
    print('HES live DT and six simulated register traces OK')
