from pathlib import Path
import subprocess
src=Path('private/silicium/Platforms/Honor/hesPkg/DarwinBoot/DarwinBoot.c').read_text()
entry=src.split('DarwinBootEntry (EFI_HANDLE')[1]
assert entry.index('HesEarly ();') < entry.index('gBS->LocateProtocol')
early=src[src.index('STATIC UINT32 mEarly'):src.index('STATIC\nEFI_STATUS\nAllocateWindow (')]
assert 'gBS' not in early and 'MmioWrite' not in early
prefix=Path('hes/scripts/test-route-d110.c').read_text().split('static void delay')[0]
test=prefix+'\n#define STATIC static\n#define VOID void\n'+early+'''
int main(void){
 regs[8]=0x4c017e74;regs[9]=0x60000051;regs[0]=0x002d0406;
 regs[512]=0x80000060;
 HesEarly();
 regs[512]=0;
 assert(mEarly[0]==8 && mEarly[1]==1 && mEarly[2]==0);
 assert(mEarly[3]==regs[0] && !mEarly[4] && mEarly[5]==0x80000060 && !mEarly[6]);
 HesEarly();
 assert(mEarly[0]==4 && !mEarly[1] && mEarly[2]==UINT32_MAX && !mEarly[5]);
}
'''
exe='private/d113-work/test-entry' if 'D113 SEC DATA' in src else 'private/d112-work/test-entry' if 'D112 SEC DATA' in src else 'private/d111-work/test-entry'
subprocess.run(['clang','-fsanitize=address,undefined','-x','c','-','-o',exe],input=test,text=True,check=True)
subprocess.run([exe],check=True)
print('D111 entry capture OK')
