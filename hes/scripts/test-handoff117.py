from pathlib import Path
import subprocess
u=Path('private/silicium')
s=(u/'Platforms/Honor/hesPkg/DarwinBoot/DarwinBoot.c').read_text()
start=s.index('  if (Check116 == 8 && Held116 != 0)')
end=s.index('  DEBUG ((DEBUG_ERROR, "D116 HOLD',start)
assert s.index('Check116 = 8') < start < end < s.index('if (Held116 && HesRange116')
efi=(u/'Build/hesPkg/DEBUG_CLANGPDB/AARCH64/hesPkg/DarwinBoot/DarwinBoot/OUTPUT/DarwinBoot.efi').read_bytes()
assert b' heshold117=%u' in efi
code=r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#include "hold117.h"
using UINT32=uint32_t;
using UINTN=size_t;
#define AsciiStrLen strlen
#define AsciiStrStr strstr
#define AsciiSPrint snprintf
#define EFI_BAD_BUFFER_SIZE 1
struct Boot {char CommandLine[1024];};
int append(Boot *Args,unsigned Check116,uint64_t Held116){
 int Status=0;
''' + s[start:end] + r'''
 return 0;
Fail: return Status;
}
int main(){
 Boot a={"-v"};
 assert(!append(&a,3,0)&&!strcmp(a.CommandLine,"-v"));
 for(unsigned i=0;i<2048;i++){
    Boot b={"-v"};
    unsigned addr=0xb8000000u+i*65536,slot=0,base=0;
    assert(!append(&b,8,addr));
    assert(sscanf(b.CommandLine,"-v heshold117=%u",&slot)==1);
    assert(hesDecode117(true,slot,base)==8&&base==addr);
    assert(append(&b,8,addr));
 }
 memset(a.CommandLine,'x',1023);
 assert(append(&a,8,0xb8000000));
}
'''
exe='private/d117-work/test-handoff'
subprocess.run(['xcrun','clang++','-std=c++17','-fsanitize=address,undefined','-Ihes/display','-x','c++','-','-o',exe],input=code,text=True,check=True)
subprocess.run([exe],check=True)
print('D117 firmware argument round-trip OK')
