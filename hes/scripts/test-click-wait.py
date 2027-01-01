"""Replay actual XNU click counters and decode the 96-byte compact record."""
import runpy, subprocess, tempfile
from pathlib import Path

here=Path(__file__).resolve().parent
src=(here.parent/'patches/xnu/hes-click-wait.patch').read_text()
body=src.split('@@',2)[2].split('@@',1)[0]
body='\n'.join(line[1:] for line in body.splitlines() if line.startswith('+'))
c=r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
''' + body + r'''
int main(void) {
    char values[61];
    uint64_t at=0x300012345678ull, quantum=6000;
    hes_click_tid[0]=56;
    hes_click_tid[1]=87;
    hes_click_tid[2]=567;
    assert(!hes_click_read(at,values));
    hes_click_arm(at,quantum);
    hes_click_observe(58,at,at,at+quantum*200,1,0,false);
    hes_click_observe(56,at,at,at+quantum*7,3,0,false);
    hes_click_observe(56,at,at,at+quantum*1001,1,0,false);
    assert(!hes_click_read(at,values));
    hes_click_save_kind(56,at+60*quantum,3);
    hes_click_save_kind(87,at-quantum*300,2);
    hes_click_save_kind(567,at,10);
    hes_click_save_kind(41,at+60*quantum,4);
    hes_click_observe(56,at,at+60*quantum,at+360*quantum,0,0,false);
    hes_click_observe(56,at,at+360*quantum,at+369*quantum,0,0,true);
    hes_click_observe(56,at,at+370*quantum,at+390*quantum,6,1,false);
    hes_click_observe(87,at,at-quantum*300,at+quantum*23,0,1,false);
    hes_click_observe(567,at,at+quantum*16,at+quantum*32,0,0,true);
    assert(hes_click_read(at,values));
    printf("MARK DPU WAITS %llx b%.60s\n", (unsigned long long)(at/24),values);
    hes_click_arm(at+0x10000000000ull,quantum);
    assert(!hes_click_kinds[0] && !hes_click_kinds[1] && !hes_click_kinds[2]);
    assert(!hes_click_read(at,values));
    hes_click_observe(56,at,at,at+quantum*64,0,0,true);
    assert(!hes_click_read(at+0x10000000000ull,values));
    return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='hes-click-') as d:
    exe=Path(d)/'test'
    subprocess.run(['xcrun','clang','-std=c11','-Wall','-Werror','-O2','-x','c','-','-o',exe],input=c,text=True,check=True)
    msg=subprocess.check_output([exe],text=True).strip()
assert len(msg)<96
parser=runpy.run_path(str(here/'panel-cadence.py'))
field=parser['click_wait_fields']
report=field(msg)
lines=list(parser['wait_lines'](report,124000))
assert len(lines)==6 and 'WindowServer longest_ready_us=2250 blocked_us=75000 wake_offset_us=90000 hint=port-set' in lines[0]
assert 'registered=1 wake_8ms_from_lift=0000000000011000' in lines[0]
assert 'registered=1 wake_8ms_from_lift=1000000000000000' in lines[1]
assert 'registered=1 wake_8ms_from_lift=0000000000000000' in lines[2]
assert 'registered=0' in lines[3]
assert not field(msg[:-1]+'_') and not field(msg[:-1])
legacy=field('MARK DPU WAITS 1 2008 0 0 0 0 0')
assert legacy and 'registered' not in next(parser['wait_lines'](legacy,4000))
assert 'Dock' in lines[1] and 'result=timeout from_before_lift=1' in lines[1]
assert 'Spotlight longest_ready_us=4000' in lines[2] and 'blocked_us' not in lines[2]
match=parser['wait_precheck']
assert list(match(report,report[0],20000,85000,124000))==['WindowServer~70000']
assert list(match(report,report[0],0,8000,124000))==['Dock~5750']
assert not list(match(report,report[0]+1,20000,85000,124000))
assert not list(match(report,report[0],20000,55000,75000))
assert not list(match(report,report[0],89000,4000,124000))
assert not field(msg+' 0') and not field(msg.rsplit(' ',1)[0]+' 10000000000')
assert not field('MARK DPU WAITS 1 3ff 0 0 0 0 0')
assert not field('MARK DPU WAITS 1 0 0 0 0 0 0')
print('HES main thread waits, scheduling delay, clip, role isolation, expiry and decoder OK')
