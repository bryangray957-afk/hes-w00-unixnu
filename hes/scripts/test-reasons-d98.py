from pathlib import Path
import subprocess,tempfile
u=Path('private/silicium')
c=(u/'Platforms/Honor/hesPkg/DarwinBoot/DarwinBoot.c').read_text()
probe=Path('hes/scripts/hes-reasons-d98.inc').read_text()
assert probe in c and probe.count('MmioWrite32')==2
efi=(u/'Build/hesPkg/DEBUG_CLANGPDB/AARCH64/hesPkg/DarwinBoot/DarwinBoot/OUTPUT/DarwinBoot.efi').read_bytes()
for label in ['D98 PET ST','D98 PET SKIPPED','D98 OWNER','D98 UEFI SEC']:
 assert label.encode('utf-16-le') in efi
mock=r'''
#include <assert.h>
typedef unsigned UINT32,UINTN,BOOLEAN;
typedef unsigned char UINT8;
#define FALSE 0
#define DiagDraw(...)
#define HES_ROW(...)
#define EFI_ERROR(x) (x)
static unsigned mode,writes,seconds,polls;
static int stall(unsigned us){if(us==1000000)seconds++;else {assert(us==1);polls++;}return 0;}
static struct {int (*Stall)(unsigned);} bs={stall},*gBS=&bs;
static void HesPonHistory(void){}
static unsigned MmioRead32(unsigned a){
 if(a>=0xc403000 && a<0xc403000+610*4)return a==0xc403000+609*4 && mode!=2?0x15:0;
 switch(a){
 case 0x1468065c:return 0;
 case 0xc400000:return mode==1?0:0x80000001;
 case 0xc400004:return 610;
 case 0xc42a000+609*4:return mode==3?2:0;
 case 0xc900000+609*512+8:return mode==6?0:mode==7?5:1;
 default:assert(0);}
}
static int HesPonByte(unsigned id,unsigned reg,UINT8 *v){
 if(id!=609||mode==4)return 0;
 switch(reg){
 case 0x46:*v=0x80;break;
 case 0x47:*v=mode==8&&seconds==30?1:0;break;
 case 0x4a:*v=mode==5?0:0x4c;break;
 case 0x4b:*v=0x1d;break;
 case 0x50:*v=7;break;
 default:assert(0);}
 return 1;
}
static void MmioWrite32(unsigned a,unsigned v){
 assert(seconds==30 && writes<2);
 assert(a==0xc900000+609*512+(writes?0:16));
 assert(v==(writes?0x470:0x80));writes++;
}
int main(void){for(mode=0;mode<9;mode++){writes=seconds=polls=0;
''' + probe + '''
assert(writes==((mode==0||mode==6||mode==7)?2:0));
assert(seconds==76 && polls==(mode==6?1000:0));}}
'''
with tempfile.TemporaryDirectory() as d:
 b=Path(d)/'test'
 subprocess.run(['cc','-x','c','-','-o',b],input=mock,text=True,check=True)
 subprocess.run([b],check=True,timeout=3)
print('D98 single pulse, owner, mapping, signature, timeout, denied and stale register tests OK')
