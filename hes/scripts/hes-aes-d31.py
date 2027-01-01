from pathlib import Path
import json,subprocess
root=Path(__file__).resolve().parents[2]
tree=next((root/'upstream/out/hes').glob('*/*/tree'))
work=root/'private/d31-work'
src=root/'upstream/drivers/SoftwareAES/NativeAES.cpp'
cmd=json.loads((tree/'build/armcpu/compile-command.json').read_text())
cmd=[str(src) if a.endswith('/ArmCpu.cpp') else str(work/'NativeAES.o') if a.endswith('/ArmCpu.o') else a for a in cmd]
record=next(tree.glob('build/xnu/ios-obj/*/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json'))
cwd=json.loads(record.read_text().strip().rstrip(','))['directory']
subprocess.run(cmd+['-DNATIVE_AES_DARWIN26=1'],cwd=cwd,check=True)
# Reserve unique link symbols; the board's fileset linker must resolve every
# reference against the actual IOAccelerator kext before an image is packed.
import sys,struct
sys.path.insert(0,str(tree/'kits/XnuPrelink'))
from kc_image import Image
family='com.apple.iokit.IOCryptoAcceleratorFamily'
b=(root/'private/d29-work/kernel.macho').read_bytes()
kc=Image(b)
exports={n:a for a,names in Image(b,kc.entries[family][1]).symbols().items() for n in names}
obj=work/'NativeAES.o'
names=[n for n in subprocess.check_output(['nm','-u',obj],text=True).split() if n.startswith('__ZN16IOAESAccelerator')]
assert len(names)==11 and all(n in exports for n in names)
data=obj.read_bytes()
asm=[]
for n in names:
 alias=n.replace('IOAES','HSAES')
 assert data.count(n.encode()+b'\0')==1
 data=data.replace(n.encode()+b'\0',alias.encode()+b'\0')
 if 'gMetaClass' in n:
  asm+=['.data','.p2align 14',f'.space {exports[n]%16384}',f'.globl {alias}',alias+':','.quad 0']
 else:
  asm+=['.section __TEXT,__hes_aes,regular,pure_instructions','.p2align 2',f'.globl {alias}',alias+':','brk #0']
(work/'imports.S').write_text('\n'.join(asm)+'\n')
(work/'hes-aes.o').write_bytes(data)
subprocess.run([cmd[0],next(a for a in cmd if a.startswith('--target=')),'-c',work/'imports.S','-o',work/'imports.o'],check=True)
subprocess.run(['xcrun','ar','rcs',tree/'build/armcpu/libArmCpu.a',work/'hes-aes.o',work/'imports.o'],check=True)
