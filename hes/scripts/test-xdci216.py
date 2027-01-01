"""Exercise the actual late class registration and child attach sequence."""
from pathlib import Path
import subprocess,tempfile
src=Path('hes/usb/HesXdci.cpp').read_text()
cpp=r'''
#include <cstdint>
#include <cassert>
unsigned mode,refs,detaches,inits;
struct OSSymbol {
 static OSSymbol *withCString(const char*){static OSSymbol n; if(mode==1)return nullptr;refs++;return &n;}
 void release()const{refs--;}
};
struct AppleUSBXDCI {};
struct OSMetaClass {
 static OSMetaClass *getMetaClassWithName(const OSSymbol*){static OSMetaClass m;return mode==2?nullptr:&m;}
 unsigned getClassSize(){return mode==3?0:sizeof(AppleUSBXDCI);}
 static void *preModLoad(const char *n){return mode==4?nullptr:(void*)n;}
 static int postModLoad(void*){return mode==5;}
};
struct {const char *name;}g_kernel_kmod_info={"kernel"};
void hes_xdci_init(){inits++;}
constexpr unsigned kIOMapInhibitCache=0;
struct IOMemoryMap {
 uintptr_t getVirtualAddress(){static unsigned regs[1024];regs[72]=mode==12?0:0x33313130;return mode==10?0:uintptr_t(regs);}
 unsigned getLength(){return mode==11?128:4096;}
 void release(){refs--;delete this;}
};
struct IOService {
 IOMemoryMap *mapDeviceMemoryWithIndex(int,int){if(mode==9)return nullptr;refs++;return new IOMemoryMap;}
};
struct QcomDwc3Xdci {
 IOService *provider=nullptr;
 QcomDwc3Xdci(){refs++;}
 bool init(){return mode!=7;}
 bool attach(IOService *p){provider=p;return mode!=8;}
 void detach(IOService *){detaches++;}
 IOService *getProvider(){return mode==13?nullptr:provider;}
 void release(){refs--;delete this;}
};
#define OSTypeAlloc(T) (mode==6?nullptr:new T)
''' + src[src.index('extern "C" unsigned hes_attach_xdci'):] + '''
int main(){
 IOService nub;
 unsigned expected[]={15,9,9,9,10,10,11,12,13,14,14,14,14,14};
 for(mode=0;mode<14;mode++){
  detaches=inits=0;
  assert(hes_attach_xdci(&nub)==expected[mode]);
  assert(refs==0 && detaches==(mode>=9) && inits==(mode==0 || mode>=5));
 }
}
'''
with tempfile.TemporaryDirectory() as d:
    exe=d+'/xdci'
    subprocess.run(['xcrun','clang++','-std=c++17','-fsanitize=address,undefined','-x','c++','-','-o',exe],input=cpp,text=True,check=True)
    subprocess.run([exe],check=True)
print('D216 14 XDCI attachment and cleanup scenarios passed')
