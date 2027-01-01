from pathlib import Path
import subprocess,tempfile
u=Path('private/silicium')
c=(u/'Platforms/Honor/hesPkg/DarwinBoot/DarwinBoot.c').read_text()
probe=Path('hes/scripts/hes-reasons-d97.inc').read_text()
assert probe in c and 'MmioWrite' not in probe and 'smc #0' not in probe
assert 'HesRun93' not in c and 'D90 APSS PET' not in c
efi=(u/'Build/hesPkg/DEBUG_CLANGPDB/AARCH64/hesPkg/DarwinBoot/DarwinBoot/OUTPUT/DarwinBoot.efi').read_bytes()
for label in ['D97 IMEM','D97 R4A','D97 P%02u','D97 UEFI SEC']:
 assert label.encode('utf-16-le') in efi
mock=r'''
#include <assert.h>
typedef unsigned UINT32,UINTN;
typedef unsigned char UINT8;
#define DiagDraw(...)
#define HES_ROW(...)
#define EFI_ERROR(x) (x)
static int mode,reads,seconds;
static int stall(unsigned us){assert(us==1000000);seconds++;return 0;}
static struct {int (*Stall)(unsigned);} bs={stall},*gBS=&bs;
static void HesPonHistory(void){}
static unsigned MmioRead32(unsigned a){
 switch(a){
 case 0x1468065c:return 0;
 case 0xc400000:return mode==1?0:0x80000001;
 case 0xc400004:return 2;
 case 0xc403000:case 0xc403004:return mode==2?0x115:0x15;
 case 0xc42a000:return 3;
 case 0xc42a004:return 0;
 default:assert(0);}
}
''' + c[c.index('STATIC BOOLEAN\nHesPonByte'):c.index('STATIC VOID\nHesPonHistory')].replace('STATIC BOOLEAN','static int').replace('FALSE','0').replace('TRUE','1').replace('MmioWrite32 (Obs, (1U << 27) | (Offset << 4));','assert(!mode && Obs==0xc4c0020 && Offset==((unsigned[]){0x46,0x47,0x4a,0x4b,0x50})[reads]);reads++;*Value=0;return 1;') + '''
int main(void){for(mode=0;mode<3;mode++){reads=seconds=0;
''' + probe + '''
assert(reads==5*(!mode)&&seconds==55);}}
'''
with tempfile.TemporaryDirectory() as d:
 b=Path(d)/'test'
 subprocess.run(['cc','-x','c','-','-o',b],input=mock,text=True,check=True)
 subprocess.run([b],check=True,timeout=3)
print('D97 observer selection, missing APID, unsupported version and display OK')
