"""Exercise the provider lifecycle including cleanup on partial failures."""
from pathlib import Path
import subprocess,tempfile
s=Path("hes/usb/HesDwc3.cpp").read_text()
code=r'''
#include <cassert>
#include <cstdint>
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
 uintptr_t getVirtualAddress(){return uintptr_t(regs);}
 unsigned getLength(){return mode==10?16:4096;}
};
struct IODeviceMemory:Object{
 static IODeviceMemory *withRange(unsigned p,unsigned n){
 assert(p==0xa60c000 && n==4096);return mode==4?nullptr:new IODeviceMemory;}
};
struct OSArray:Object{
 static OSArray *withCapacity(int){return new OSArray;}
 bool setObject(Object*){return true;}
};
struct IOService:Object{
 static IOService *getPlatform(){static IOService platform;return mode==1?nullptr:&platform;}
 bool init(){return mode!=3;}
 template<typename... T>bool setProperty(T...){return mode!=11;}
 void setDeviceMemory(OSArray*){}
 void setName(const char*){}
 bool attach(IOService*){return attached=(mode!=5);}
 void detach(IOService*){attached=0;}
 IOMemoryMap *mapDeviceMemoryWithIndex(int,int){return mode==9?nullptr:new IOMemoryMap;}
 bool start(IOService*){assert(attached);return mode!=7;}
 void registerService(){assert(attached);published++;}
};
''' + s[s.index("class QcomDwc3Nub"):]+r'''
int main(){
 for(mode=1;mode<=11;mode++){
   attached=published=0;regs[72]=mode==6?0:0x33313130;
   unsigned rc=hes_publish_dwc3();
   assert(rc==(mode<=8?mode:mode==11?4:6));
   assert(live==1 && attached==(mode==8) && published==(mode==8));
 }
}
'''
with tempfile.TemporaryDirectory() as d:
    exe=d+"/nub"
    subprocess.run(["xcrun","clang++","-std=c++17","-fsanitize=address,undefined","-x","c++","-","-o",exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print("D212 11 provider scenarios passed")
