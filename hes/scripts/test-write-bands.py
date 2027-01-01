"""Exercise both inserted XNU accounting blocks against a host atomic shim."""
from pathlib import Path
import subprocess
import tempfile

patch = (Path(__file__).resolve().parents[1]/'patches/xnu/hes-write-bands.patch').read_text()
added = '\n'.join(line[1:] for line in patch.splitlines() if line.startswith('+\t'))
decl, immediate, deferred = added.split('hes_before = ')
source = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int64_t SInt64;
static SInt64 OSAddAtomic64(SInt64 n, SInt64 *p) { return __atomic_fetch_add(p,n,__ATOMIC_RELAXED); }
static char mark[96];
static int calls;
void hes_record(const char *s) { ++calls; strcpy(mark,s); }
#define task_best_name(t) "Example Writer"
#define task_pid(t) 15
#define absolutetime_to_nanoseconds(t,n) (*(n)=123000000)
static struct { SInt64 task_immediate_writes, task_deferred_writes; } counters;
static void write_count(int immediate, int is_external_device, uint32_t io_size) {
    __typeof__(counters) *writes_counters_to_update = &counters;
''' + decl + 'if (immediate) { hes_before = ' + immediate + '\n} else { hes_before = ' + deferred + r'''
    }
}
int main(void) {
    write_count(1,0,(1u<<26)-1);
    write_count(0,1,4096);
    assert(!calls);
    write_count(1,0,1);
    assert(calls==1 && !strcmp(mark,"MARK WRITE ms=123 pid=15 ext=0 kind=i mib=64 Example Writer"));
    write_count(1,0,4096);
    assert(calls==1 && counters.task_immediate_writes==(1u<<26)+4096);
    write_count(0,1,1u<<27);
    assert(calls==2 && !strcmp(mark,"MARK WRITE ms=123 pid=15 ext=1 kind=d mib=128 Example Writer"));
    assert(counters.task_deferred_writes==(1u<<27)+4096);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/'bands'
    subprocess.run(['cc','-std=c11','-Wall','-Werror','-x','c','-','-o',exe],input=source,text=True,check=True)
    subprocess.run([exe],check=True)
print('Logical write accounting and 64 MiB boundaries OK')
