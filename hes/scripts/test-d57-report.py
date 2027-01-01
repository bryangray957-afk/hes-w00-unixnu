"""Exercise the diagnostic formatter from the patched kernel source."""
from pathlib import Path
import subprocess, tempfile
s = next(Path('upstream/out/hes').glob('*/*/tree/.cache/xnu-work/osfmk/kern/debug.c')).read_text()
fragment = s[s.index('static char report[313];', s.index('/* D53: collect')):]
fragment = fragment[:fragment.index('hes_panic_rows(report);')]
code = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
const char *hes_copy_label(void) { return "D57 CD B9DC6A1C8A21 TC 5 OE 1 ADJ 1 EVT 19 RC 0"; }
static void test(unsigned count, const char *comm, const char *first_message) {
    uintptr_t pcs[16];
    for(unsigned i=0;i<16;i++) pcs[i]=0xfffffff000000000ULL+i;
''' + fragment + r'''
    assert(strlen(report)==312);
    assert(!memcmp(report,first_message,strnlen(first_message,78)));
    assert(!memcmp(report+78,"D53 PROC ",9));
    if(!*comm) assert(!memcmp(report+87,"UNKNOWN",7));
    if(count==16) assert(!memcmp(report+297,"0000000F ",9));
    assert(!memcmp(report+156,hes_copy_label(),strlen(hes_copy_label())));
}
int main(void) {
    test(16,"xpcproxy","AMFI: failed to create OSDictionary copy");
    test(0,"","short");
    test(8,"launchd","12345678901234567890123456789012345678901234567890123456789012345678901234567890123");
}
'''
with tempfile.TemporaryDirectory() as d:
    subprocess.run(['clang','-x','c','-Wall','-Werror','-o',d+'/test','-'],input=code,text=True,check=True)
    subprocess.run([d+'/test'],check=True)
print('D57 four rows and 0/8/16 frame bounds OK')
