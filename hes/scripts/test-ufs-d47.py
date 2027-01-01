from pathlib import Path
import subprocess, tempfile
from ufs_d47 import combined_probe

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
static unsigned reads;
static unsigned vals[]={0x400,0xd5c7031f,1,0x10f,0,1,2,0x12340000,8,0};
static unsigned MmioRead32(uintptr_t a) {
    static const unsigned offsets[]={8,0,0x34,0x30,0x300,0x60,0x58,0x50,0x54,0x58};
    assert(reads<10 && a==0x1d84000+offsets[reads]);
    return vals[reads++];
}
static void sample(void)
''' + combined_probe() + '''
int main(void) {
    sample();
    assert(reads==10);
    for(unsigned i=0;i<5;i++){
        reads=0; vals[i]^=1; sample(); vals[i]^=1;
        assert(reads==5);
    }
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'simulate'
    subprocess.run(['clang','-Wall','-Werror','-x','c','-','-o',exe],input=code,text=True,check=True)
    log=subprocess.check_output([exe],text=True)
    assert 'D47 RUN 1 DB 00000002/00000000 BA 00000008:12340000' in log
    assert log.count('queue skipped')==5
    print('D47 queue snapshot and five skip paths OK')
