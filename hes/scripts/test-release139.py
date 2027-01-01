from pathlib import Path
from uuid import UUID
base=Path('private/silicium')
board=base/'Platforms/Honor/hesPkg'
sec=(board/'Sec112/Sec.c').read_text()
assert sec.index('gHesRelease139 = 0;') < sec.index('PlatformInitialize ();') < sec.index('UINT32 Release139[2]') < sec.index('BuildGuidDataHob (&mRelease139Guid')
lib=(board/'Detach139/ArmSmmuDetachLib.c').read_text()
assert lib.index('ArmSmmuFreeContextBank (i);') < lib.index('gHesRelease139 |= 1U << i;')
out=base/'Build/hesPkg/DEBUG_CLANGPDB'
assert 'hesPkg/Detach139' in (out/'AARCH64/hesPkg/Sec112/Sec/OUTPUT/Sec.inf').read_text()
guid=UUID('d1394a21-1eeb-44be-9733-b48a264c1750').bytes_le
assert guid in (out/'FV/SILICIUM_UEFI.fd').read_bytes()[:1048576]
efi=(out/'AARCH64/hesPkg/DarwinBoot/DarwinBoot/OUTPUT/DarwinBoot.efi').read_bytes()
assert guid in efi and b' rel139=%u' in efi
print('D139 linked cleanup record and HOB checks OK')
import subprocess,tempfile
src=(board/'DarwinBoot/DarwinBoot.c').read_text()
start=src.index('  {\n    VOID *H = GetFirstGuidHob (&mRelease139Guid);')
end=src.index('  DEBUG ((DEBUG_ERROR, "D110 SMR ',start)
code=r'''
#include <stdint.h>
#include <stdio.h>
#include <assert.h>
#include <string.h>
#define VOID void
#define UINT32 uint32_t
#define UINTN size_t
#define CONST const
#define GetFirstGuidHob(g) hob
#define GET_GUID_HOB_DATA_SIZE(h) size
#define GET_GUID_HOB_DATA(h) h
#define AsciiStrStr strstr
#define AsciiStrLen strlen
#define AsciiSPrint snprintf
struct Boot {char CommandLine[64];};
static void append(struct Boot *Args,UINT32* hob,unsigned size){
'''+src[start:end]+r'''
}
int main(void){
 struct Boot b={"-v"};
 UINT32 words[]={0x13908,0};
 append(&b,NULL,8);append(&b,words,8);
 words[0]=0x1390a;words[1]=~words[0];append(&b,words,8);
 assert(!strcmp(b.CommandLine,"-v"));
 words[0]=0x13908;words[1]=~words[0];append(&b,words,4);assert(!strcmp(b.CommandLine,"-v"));
 append(&b,words,8);append(&b,words,8);
 unsigned value;char extra;
 assert(sscanf(b.CommandLine,"-v rel139=%u%c",&value,&extra)==1 && value==0x13908);
 memset(b.CommandLine,'x',63);b.CommandLine[63]=0;
 append(&b,words,8);assert(!strstr(b.CommandLine,"rel139"));
}
'''
tmp=tempfile.TemporaryDirectory()
exe=str(Path(tmp.name)/'test-rel139')
subprocess.run(['clang','-std=c11','-fsanitize=address,undefined','-x','c','-','-o',exe],input=code,text=True,check=True)
subprocess.run([exe],check=True)
print('D139 release record argument validation OK')

# Execute the generated cleanup functions against a memory-only register model.
header=(board/'Detach139/SmmuV2.h').read_text()
defines='\n'.join(line for line in header.splitlines() if line.startswith(
    ('#define CBAR_', '#define ARM_SMMU_GR1_CBAR(', '#define ARM_SMMU_CB_')))
body=lib[lib.index('ArmSmmuDisableContextBank (IN'):lib.index('BOOLEAN\nArmSmmuSkipStream')]
model=r'''
#include <assert.h>
#include <stdint.h>
#define UINT32 uint32_t
#define IN
static unsigned fsr,cbar,step;
static void put(unsigned bank,unsigned off,uint64_t value){
    assert(bank==3);
    switch(step++){
    case 0:assert(off==0x20 && !value);break;
    case 1:assert(off==0x28 && !value);break;
    case 2:assert(off==0x30 && !value);break;
    case 3:assert(off==0x58 && fsr && value==fsr);break;
    default:assert(0);
    }
}
#define ArmSmmuCbWrite64(d,b,o,v) put(b,o,v)
#define ArmSmmuCbWrite(d,b,o,v) put(b,o,v)
#define ArmSmmuCbRead(d,b,o) (assert(step==3 && (b)==3 && (o)==0x58),fsr)
#define ArmSmmuGr1Read(d,o) (assert((o)==12 && step==3+!!fsr),cbar)
#define ArmSmmuGr1Write(d,o,v) do {assert((o)==12);cbar=(v);}while(0)
#define STATIC static
#define VOID void
''' + defines + '\nstatic void\n' + body + r'''
int main(void){
    for(unsigned i=0;i<2048;i++){
        step=0; fsr=i&1?0x400:0;
        unsigned type=i>>9,vmid=(i>>1)&255;
        unsigned initial=(type<<16)|vmid;
        cbar=initial;
        ArmSmmuFreeContextBank(3);
        assert(step==3+!!fsr);
        assert(cbar==((type==3 || (type==1 && vmid!=255))?0x100ff:initial));
    }
}
'''
subprocess.run(['clang','-std=c11','-fsanitize=address,undefined','-x','c','-','-o',exe],input=model,text=True,check=True)
subprocess.run([exe],check=True)
print('D139 cleanup replay: 2048 simulated register combinations OK')
