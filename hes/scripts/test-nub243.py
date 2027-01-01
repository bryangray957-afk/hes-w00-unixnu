"""Exercise the provider lifecycle including cleanup on partial failures."""
from pathlib import Path
import subprocess,tempfile
s=Path("hes/usb/HesDwc3_243.cpp").read_text()
s=s[:s.index('    using IOService::getProperty;')]+s[s.index('    unsigned checkCore(){'):]
code=r'''
#include <cassert>
#include <cstdint>
#include <cstring>
unsigned mode,live,attached,published,regs[1024];
#define OSTypeAlloc(T) (mode==2?nullptr:new T)
#define OSDeclareDefaultStructors(T)
#define OSDefineMetaClassAndStructors(T,B)
constexpr int kIOMapInhibitCache=0;
struct Object {
 Object(){++live;}
 virtual ~Object(){--live;}
 void release(){delete this;}
};
struct IOMemoryMap:Object{
 uintptr_t getVirtualAddress(){return mode==12?0:uintptr_t(regs);}
 unsigned getLength(){return mode==10?16:4096;}
};
struct IODeviceMemory:Object{
 unsigned getPhysicalAddress(){return mode==14?0:0xa60c000;}
 unsigned getLength(){return mode==15?16:4096;}
 static IODeviceMemory *withRange(unsigned p,unsigned n){
 assert(p==0xa60c000 && n==4096);return mode==4?nullptr:new IODeviceMemory;}
};
struct OSArray:Object{
 static OSArray *withCapacity(int){return new OSArray;}
 bool setObject(Object*){return true;}
};
struct OSData {
 char bytes[sizeof("standardBringup")]={};
 unsigned getLength()const{return sizeof(bytes)-(mode==20);}
 bool isEqualTo(const void *p,unsigned n)const{return n==sizeof(bytes) && !memcmp(bytes,p,n);}
};
#define OSDynamicCast(T,data) (data)
struct IOService:Object{
 OSData config;
 bool verified=false;
 static IOService *getPlatform(){static IOService platform;return mode==1?nullptr:&platform;}
 bool init(){return mode!=3;}
 bool setProperty(const char*,bool){return mode!=11;}
 bool setProperty(const char *key,void *p,unsigned n){
  if(!strcmp(key,"bus-number"))return mode!=11;
  assert(!strcmp(key,"configuration-string") && !attached && !published);
  assert(n==sizeof(config.bytes) && !memcmp(p,"standardBringup",n));
  memcpy(config.bytes,p,n);
  if(mode==21)config.bytes[n-1]='X';
  return mode!=18;
 }
 OSData *getProperty(const char *key){
  assert(!strcmp(key,"configuration-string") && !attached && !published);
  verified=true;return mode==19?nullptr:&config;
 }
 IODeviceMemory *range=nullptr;
 ~IOService(){delete range;}
 void setDeviceMemory(OSArray*){range=new IODeviceMemory;}
 IODeviceMemory *getDeviceMemoryWithIndex(int){return mode==13?nullptr:range;}
 void setName(const char*){}
 bool attach(IOService*){assert(verified);return attached=(mode!=5);}
 void detach(IOService*){attached=0;}
 IOMemoryMap *mapDeviceMemoryWithIndex(int,int){return mode==9?nullptr:new IOMemoryMap;}
 bool start(IOService*){assert(attached);return mode!=7;}
 void registerService(){assert(attached);published++;}
};
void hes_checkpoint243(unsigned){}
void baseline243(volatile const uint32_t*){} static volatile const uint32_t *irqRegs243; bool install243(IOService*){return true;} unsigned hes_attach_xdci(IOService*){assert(published);return 15;}
''' + s[s.index("class QcomDwc3Nub"):]+r'''
int main(){
 for(mode=1;mode<=21;mode++){
   attached=published=0;regs[72]=mode==6?0:0x33313130;
   unsigned detail=0;
   unsigned rc=hes_publish_dwc3(&detail,[]()->volatile uint32_t*{
     static uint32_t alt[1024];alt[72]=mode==17?0:0x33313130;
     return mode==16?nullptr:alt;
   });
   const unsigned stage[]={0,1,2,3,4,5,6,7,15,8,8,4,8,6,6,6,6,6,4,4,4,4};
   const unsigned codes[]={0,0,0,0,0,0,30,24,24,27,29,0,28,25,26,31,8,16,0,0,0,0};
   assert(rc==stage[mode] && detail==codes[mode]);
   assert(live==1 && attached==(rc>=8) && published==(rc>=8));
 }
}
'''
with tempfile.TemporaryDirectory() as d:
    exe=d+"/nub"
    subprocess.run(["xcrun","clang++","-std=c++17","-fsanitize=address,undefined","-x","c++","-","-o",exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print("D243 21 provider cases including OSData length and NUL checks passed")
query=s[s.index('    IOReturn getInterruptType'):s.index('    IOReturn registerInterrupt')]
code=r'''
#include <cassert>
#include <cstdint>
#define OSDynamicCast(T,x) (x)
using IOReturn=int;
constexpr int kIOReturnBadArgument=1,kIOReturnNoInterrupt=2,kIOReturnSuccess=0,kIOInterruptTypeLevel=2;
struct OSData {
 uint32_t id=165,len=4;
 unsigned getLength(){return len;}
 void *getBytesNoCopy(){return &id;}
};
struct OSArray{OSData *data;OSData* getObject(int i){assert(!i);return data;}};
struct IOService{OSArray *arr;OSArray* getProperty(const char *key){
 assert(!__builtin_strcmp(key,"IOInterruptSpecifiers"));return arr;}};
struct Controller{virtual int getInterruptType(IOService*,int,int*)=0;};
struct Usb:Controller{
''' + query + r'''
};
int main(){
 Usb u; OSData d; OSArray a{&d}; IOService n{&a}; int t=0;
 assert(u.getInterruptType(nullptr,0,&t)==1);
 assert(u.getInterruptType(&n,1,&t)==1);
 assert(u.getInterruptType(&n,0,nullptr)==1);
 assert(!u.getInterruptType(&n,0,&t) && t==2);
 d.id=164;assert(u.getInterruptType(&n,0,&t)==2);
 d.id=165;d.len=3;assert(u.getInterruptType(&n,0,&t)==2);
 a.data=nullptr;assert(u.getInterruptType(&n,0,&t)==2);
 n.arr=nullptr;assert(u.getInterruptType(&n,0,&t)==2);
}
'''
with tempfile.TemporaryDirectory() as d:
    exe=d+'/query'
    subprocess.run(['xcrun','clang++','-std=c++17','-x','c++','-','-o',exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print('D243 interrupt specifier validation passed')
code=r'''
#include <cassert>
struct OSObject{};
unsigned flags;
void hes_mark225(unsigned mask){flags|=mask;}
extern "C" unsigned hes_native225(){return flags;}
''' + s[s.index('static unsigned firstMissing'):s.index('class QcomDwc3Nub')] + r'''
int main(){
 OSObject value;
 property243("before",nullptr);assert(!flags && !firstMissing);
 flags=1;assert(property243("present",&value)==&value && flags==65);
 property243("a",nullptr);property243("b",nullptr);
 assert(flags==193 && hes_missing243(false)==0xe40c292c && hes_missing243(true)==0xe70c2de5);
 property243("usb-device-slp-ddr",nullptr);property243("usb-device-slp-ddr",nullptr);
 property243("eps-dir-bitmap",nullptr);assert(hes_sequence243()==0x36);
 trace243(4096);assert(flags==4289);
 flags|=2;property243("after",nullptr);trace243(8192);
 assert(flags==4291 && lastMissing==0xf132f851);
}
'''
with tempfile.TemporaryDirectory() as d:
    exe=d+'/access'
    subprocess.run(['xcrun','clang++','-std=c++17','-x','c++','-','-o',exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print('D243 native trace window and property hashes passed')
