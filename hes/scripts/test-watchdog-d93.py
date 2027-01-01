from pathlib import Path
import subprocess,tempfile
import os
rev=os.environ.get('HES_REV','93')
assert rev in ('93','94','95')
s=Path(f'hes/scripts/hes-watchdog-d{rev}.inc').read_text()
u=Path('private/silicium')
assert s in (u/'Platforms/Honor/hesPkg/DarwinBoot/DarwinBoot.c').read_text()
efi=(u/'Build/hesPkg/DEBUG_CLANGPDB/AARCH64/hesPkg/DarwinBoot/DarwinBoot/OUTPUT/DarwinBoot.efi').read_bytes()
for label in ('D93 ENABLE','D93 STOP RETRY','D93 UEFI SEC','D93 %s SEC'):
 label=label.replace('D93','D'+rev)
 assert label.encode('utf-16-le') in efi
mock=r'''
#include <assert.h>
#include <stddef.h>
typedef unsigned UINT32,BOOLEAN;
#define STATIC static
#define VOID void
#define TRUE 1
#define FALSE 0
#define EFI_ERROR(x) (x)
#define DiagDraw(a,b) ((void)0)
static unsigned mode,t,on,age,stops,pets,sets;
static int stall(unsigned us){
 if(us==1000000){t++;age+=1000;}
 assert(!on || age<25000);
 return mode==4 && t==3;
}
static struct { int (*Stall)(unsigned); } bs={stall},*gBS=&bs;
static unsigned MmioRead32(unsigned a){return a==0x17600008?0:819125;}
static unsigned HesCall93(unsigned id,unsigned a,unsigned b,unsigned *c,unsigned *v){
 switch(id){
 case 0x86000006:*c=on; if(on && (mode==6 || (mode==7 && !pets))) *c|=0x80000000u;*v=age;return 0;
 case 0x86000008:assert(a==25000 && b==25000 && !on);sets++;return mode==5;
 case 0x86000007:if(on){pets++;if(mode!=2)age=0;}return 0;
 case 0x86000005:if(a==3){on=1;if(mode>=6)age=0;return 0;}assert(a==2);stops++;
 if(mode==3 && stops==1)return 1;
 on=0;return 0;
 default:assert(0);
 }
}
#define ROW93(...) ((void)0)
'''+s[s.index('#define READ93'):s.index('#define ROW93')]+s[s.index('STATIC VOID HesRun93'):]+r'''
int main(void){
 for(mode=0;mode<NUM_MODES;mode++){
 t=stops=sets=pets=0;age=18000;on=mode==1;
 HesRun93();
 if(mode==1){assert(on && !sets && !stops);continue;}
 assert(!on && sets==1 && stops==(mode==3?2:1));
 if(mode==0 || mode>=6)assert(t==75 && pets==16);
 if(mode==2||mode==5)assert(t==0);
 if(mode==4)assert(t==3);
 }
}
'''
with tempfile.TemporaryDirectory() as d:
 b=Path(d)/'test'
 subprocess.run(['cc','-DNUM_MODES='+('8' if rev=='95' else '6'),'-x','c','-','-o',b],input=mock,text=True,check=True)
 subprocess.run([b],check=True,timeout=3)
print(f'D{rev} cadence, state guard, failed pet, stop retry, stall and setup failure OK')
