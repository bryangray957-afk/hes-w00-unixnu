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
 void start(IOService*){assert(mode==0);} bool init(){return mode!=7;}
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
    subprocess.run(['xcrun','clang++','-DHES_XDCI217','-std=c++17','-fsanitize=address,undefined','-x','c++','-','-o',exe],input=cpp,text=True,check=True)
    subprocess.run([exe],check=True)
print('D243 14 XDCI attachment and cleanup scenarios passed')
body=src.split('#ifdef HES_XDCI217\n    bool start',1)[1].split('#else\n    bool start',1)[0]
code=r'''
#include <cassert>
#include <cstdint>
#define HES_XDCI218
#define HES_XDCI219
unsigned result217,mode,refs,flags;
constexpr int kIOInterruptTypeLevel=1,kIOReturnSuccess=0,kIOReturnNotReady=1;
using IOReturn=int;
constexpr int kIOMapInhibitCache=0;
struct Map{
 unsigned getLength(){return mode==3?1824:1828;}
 uintptr_t getVirtualAddress(){return 0;}
 void release(){--refs;}
};
struct IOService{ virtual int XDCI_POWER_ON(){return 1;}
 bool getProperty(const char*){return true;} bool getWorkLoop(){return flags&2;} int getInterruptType(int,int*t){*t=(flags&4)?1:0;return 0;} virtual bool start(IOService*){return mode!=1;}
 Map* mapDeviceMemoryWithIndex(int,int){static Map m;if(mode==2)return nullptr;++refs;return &m;}
};
namespace hes216{bool powered(volatile const uint32_t*){return flags&1;}unsigned prepare(volatile const uint32_t*){return mode;}}
struct Child:IOService{
 IOService *parent;
 IOService *getProvider(){return parent;}
 '''+src.split('// Only accept',1)[1].split('\n',1)[1].split('#else',1)[0]+''' bool start''' + body + r'''
};
int main(){
 Child c; IOService nub;
 c.parent=&nub;
 assert(!c.start(nullptr) && !c.start(&c));
 for(flags=0;flags<8;flags++)for(mode=1;mode<64;++mode){
    bool ok=mode==47 || mode==63; assert(c.start(&nub)==(ok && flags==7));
    assert(!refs && result217==(ok?flags+(mode==63?8:0)+((24576u+((flags&4)?1:0))<<8):mode<4?24+mode:mode));
 }
}
'''
with tempfile.TemporaryDirectory() as d:
    exe=d+'/start'
    subprocess.run(['xcrun','clang++','-std=c++17','-x','c++','-','-o',exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print('D243 child start and map cleanup passed')
native=code.split('int main(){')[0].replace('struct Child:IOService{',r'''
struct AppleUSBXDCI:IOService{
 bool start(IOService*) override {
   assert(native225==1);
   assert(XDCI_POWER_ON()==0);
   return outcome;
 }
};
struct Child:AppleUSBXDCI{
''').replace('unsigned result217,mode,refs,flags;', 'unsigned result217,mode,refs,flags,outcome;\n'+src[src.index('static unsigned native225;'):].split('#endif',1)[0])
native+=r'''
int main(){
 Child c;IOService n;c.parent=&n;
 for(outcome=0;outcome<2;outcome++)for(flags=0;flags<8;flags++)for(mode=1;mode<64;mode++){
    native225=0;
    bool enter=mode==47 && flags==7;
    assert(c.start(&n)==(enter && outcome));
    assert(!refs && native225==(enter?(outcome?31u:27u):0u));
 }
}
'''
with tempfile.TemporaryDirectory() as d:
    exe=d+'/native'
    subprocess.run(['xcrun','clang++','-DHES_NATIVE225','-std=c++17','-x','c++','-','-o',exe],input=native,text=True,check=True)
    subprocess.run([exe],check=True)
print('D243 1008 simulated native entry and return cases passed')
snap=src[src.index('    void snapshot228'):].split('#endif',1)[0]
snap+=src[src.index('    void configure229'):].split('#endif',1)[0]
case=r'''
#include <cassert>
#include <cstdint>
#include <initializer_list>
unsigned param228,marks; void hes_mark225(unsigned v){marks|=v;}
struct AppleUSBXDCI {
 unsigned char bytes[0x2650]{};
''' + snap + r'''
};
int main(){
 AppleUSBXDCI obj;
 for(unsigned cap=0;cap<64;++cap)for(int blocked : {0,0x2628,0x2638,0x448,0x450}){
    AppleUSBXDCI probe;
    if(blocked)probe.bytes[blocked]=2;
    marks=0;probe.configure229(cap);
    bool wrote=!blocked && cap && cap<=32;
    assert(marks==(wrote?0x80000000u:0));
    assert(probe.bytes[0x2628]==(blocked==0x2628?2:wrote));
    marks=0;probe.configure229(cap);assert(!marks);
 }
 obj.bytes[0x2628]=1;obj.bytes[0x2638]=2;obj.bytes[0x448]=1;
 obj.snapshot228(0);assert(param228==0x5081);
 obj.bytes[0x450]=1;obj.bytes[0x2628]=255;
 obj.snapshot228(16);assert(param228==0x70bf5081);
}
'''
with tempfile.TemporaryDirectory() as d:
    exe=d+'/snap'
    subprocess.run(['xcrun','clang++','-std=c++17','-fsanitize=address,undefined','-x','c++','-','-o',exe],input=case,text=True,check=True)
    subprocess.run([exe],check=True)
print('D243 two parameter snapshots passed')
binding=src[src.index('    void bind230'):].split('#endif',1)[0]
case=r'''
#include <cassert>
#include <cstdint>
unsigned mode, releases, calls;
constexpr int kIOMapInhibitCache=1;
namespace hes216{bool powered(volatile const uint32_t*){return mode!=7;}}
struct Map {
 uintptr_t getVirtualAddress(){return mode==5?0:mode==6?1:0x10000;}
 uint64_t getPhysicalAddress(){return mode==4?0:0x0a60c000;}
 unsigned getLength(){return mode==3?4095:4096;}
 void release(){++releases;}
} mapping;
struct Provider {
 Map *mapDeviceMemoryWithIndex(unsigned i,int opt){++calls;assert(!i && opt==1);return mode==2?nullptr:&mapping;}
} provider;
struct AppleUSBXDCI {
 unsigned char data[0x2650]{};
 Provider* getProvider(){return mode==1?nullptr:&provider;}
''' + binding + r'''
};
int main(){
 for(mode=0;mode<10;++mode){
  AppleUSBXDCI obj;
  calls=releases=0;
  obj.data[0x448]=(mode==8);obj.data[0x450]=(mode==9);
  obj.bind230();
  uintptr_t a,b;
  __builtin_memcpy(&a,obj.data+0x448,8);
  __builtin_memcpy(&b,obj.data+0x450,8);
  assert(a==(mode?uintptr_t(mode==8):uintptr_t(&mapping)));
  assert(b==(mode?uintptr_t(mode==9):0x10000));
  assert(releases==(mode>=3 && mode<=7));
  if(!mode){obj.bind230();assert(calls==1);}
  if(mode>=8)assert(!calls);
 }
}
'''
with tempfile.TemporaryDirectory() as d:
    subprocess.run(['xcrun','clang++','-std=c++17','-fsanitize=address,undefined','-x','c++','-','-o',d+'/bind'],input=case,text=True,check=True)
    subprocess.run([d+'/bind'],check=True)
print('D243 mapping ownership and rejection cases passed')
case=r'''
#include <cstdint>
#include <cassert>
enum { kIOServiceRegisteredState=1,kIOServiceMatchedState=2,kIOServiceInactiveState=4 };
struct IOService{
 unsigned s,calls;
 unsigned getState(){return s;}
 void registerService(){++calls;s=3;}
};
''' + src.split('#ifdef HES_PUBLISH231')[1].split('}\n#endif')[0]+'}' + r'''
int main(){
 for(unsigned i=0;i<8;i++){
  IOService child{i,0};
  uint32_t r[457]={};
  r[72]=0x33313130;r[449]=1u<<31;r[450]=0x1ab;r[451]=4;r[456]=3;
  publish231(&child,r);
  assert(child.calls==(!i));
  assert(report231==(0xd180ab4du|(i<<16)|((i?i:3)<<19)|(!i<<22)));
  publish231(&child,nullptr);assert(!(report231&0x80ffff));
  r[451]=~0u;publish231(&child,r);assert(!(report231&0x80ffff));
  r[451]=1u<<22;r[449]=r[450]=r[456]=0;
  publish231(&child,r);assert((report231&0x80ffff)==0x800002);
 }
}
'''
with tempfile.TemporaryDirectory() as d:
    subprocess.run(['xcrun','clang++','-std=c++17','-fsanitize=address,undefined','-x','c++','-','-o',d+'/publish'],input=case,text=True,check=True)
    subprocess.run([d+'/publish'],check=True)
print('D243 service publication and MMIO snapshots passed')
case=r'''
#include <cassert>
#include <cstdint>
struct IOService {unsigned state;};
void scan233(IOService*,unsigned){}
unsigned state231(IOService *c){return c->state;}
IOService child{};
uint32_t regs[457]={};
unsigned elapsed=0;
void IOSleep(unsigned ms){
 elapsed+=ms;
 if(elapsed==100)child.state=1;
 else if(elapsed==1000){child.state=3;regs[449]=1u<<31;regs[451]=0;regs[456]=3;}
 else {assert(elapsed==3000);child.state=4;}
}
''' + src[src.index('static unsigned history232;'):src.index('#endif\nextern "C" unsigned hes_attach_xdci')] + r'''
int main(){
 regs[72]=0x33313130;regs[451]=1u<<22;
 observe232(&child,regs);
 assert(elapsed==3000 && hes_history232()==0x04eb9190);
 elapsed=child.state=0;
 observe232(&child,nullptr);
 assert(hes_history232()==0x04030100);
}
'''
with tempfile.TemporaryDirectory() as d:
    subprocess.run(['xcrun','clang++','-std=c++17','-fsanitize=address,undefined','-x','c++','-','-o',d+'/delay'],input=case,text=True,check=True)
    subprocess.run([d+'/delay'],check=True)
print('D243 delayed matching, inactive and absent window passed')
case=r'''
#include <cassert>
#define OSDynamicCast(T,o) (o)
constexpr unsigned kIOServiceInactiveState=4,kIOServiceMatchedState=2;
struct Iter;
struct IOService{
 unsigned state=0;
 unsigned getState(){return state;}
 bool isOpen(){return state&1;}
 Iter *getClientIterator();
};
IOService entries[5];
struct Iter{
 int index=0,size=0,releases=0;
 bool valid=true;
 IOService *getNextObject(){return index<size?&entries[index++]:nullptr;}
 bool isValid(){return valid;}
 void release(){++releases;}
} iter;
IOService *unused;
Iter *IOService::getClientIterator(){iter.index=0;return state&8?nullptr:&iter;}
static unsigned clients233;
''' + src.split('static unsigned clients233;')[1].split('#else')[0]+r'''
int main(){
 IOService child;
 scan233(&child,0);
 assert(hes_clients233()==0xd3000020);
 iter.size=1;entries[0].state=4;
 scan233(&child,1);
 iter.size=5;entries[1].state=2;child.state=1;
 scan233(&child,2);
 iter.valid=false;scan233(&child,3);
 assert(hes_clients233()==(0xd3000020u|(33u<<6)|(63u<<12)));
 assert(iter.releases==4);
 child.state=8;scan233(&child,0);
 assert(hes_clients233()==0xd3000000u);
}
'''
with tempfile.TemporaryDirectory() as d:
    subprocess.run(['xcrun','clang++','-std=c++17','-fsanitize=address,undefined','-x','c++','-','-o',d+'/clients'],input=case,text=True,check=True)
    subprocess.run([d+'/clients'],check=True)
print('D243 absent, inactive, multiple, invalid and missing iterator cases passed')
case=r'''
#include <cassert>
#include <cstring>
struct Provider {
 bool matches,existing,written;
 bool metaCast(const char *s){assert(!strcmp(s,"IOUSBDeviceController"));return matches;}
 bool getProperty(const char *s){assert(!strcmp(s,"ConfigurationType"));return existing;}
 void setProperty(const char *s,const char *v){assert(!strcmp(s,"ConfigurationType")&&!strcmp(v,"standardBringup"));written=true;}
};
int main(){
 for(unsigned i=0;i<32;i++){
  Provider p{bool(i&1),bool(i&2),false};
  auto child=&p;
  unsigned before=i>>2;
''' + src.split('#ifdef HES_CONFIG234')[1].split('#endif')[0] + r'''
  assert(p.written==(i==1));
 }
}
'''
with tempfile.TemporaryDirectory() as d:
    subprocess.run(['xcrun','clang++','-std=c++17','-x','c++','-','-o',d+'/config'],input=case,text=True,check=True)
    subprocess.run([d+'/config'],check=True)
print('D243 32 configuration selection cases passed')
case=r'''
#include <cassert>
#include <cstring>
struct OSString {
 const char *s;
 bool isEqualTo(const char *v){return !strcmp(s,v);}
};
#define OSDynamicCast(T,v) (v)
struct IOService{
 OSString value{"standard"};
 bool match=true;
 unsigned mode=0;
 OSString *getProperty(const char*){return &value;}
 bool metaCast(const char*){return match;}
 bool setProperty(const char*,const char *v){
   if(mode==0)value.s=v;
   return mode!=1;
 }
};
''' + src.split('#ifdef HES_OVERRIDE235')[1].split('#endif\n#ifdef HES_PUBLISH231',1)[0]+r'''
int main(){
 IOService child;
 select235(&child,0);assert(config235==0x877);
 select235(&child,0);assert(config235==0x842);
 child.value.s="standard";child.mode=1;
 select235(&child,0);assert(config235==0x817);
 child.mode=2;select235(&child,0);assert(config235==0x837);
 select235(&child,1);assert(config235==0x807);
 child.match=false;select235(&child,0);assert(config235==0x807);
}
'''
with tempfile.TemporaryDirectory() as d:
    subprocess.run(['xcrun','clang++','-std=c++17','-x','c++','-','-o',d+'/override'],input=case,text=True,check=True)
    subprocess.run([d+'/override'],check=True)
print('D243 override, readback and exclusion cases passed')
sample=src[src.index('extern "C" unsigned hes_config_sample243()'):].split('#endif',1)[0]
case=case.split('int main(){')[0]+"unsigned report231;\n"+sample+r'''
int main(){
 IOService child;
 assert(hes_config_sample243()==0);
 for(unsigned state=0;state<8;state++){
  for(unsigned mode=0;mode<3;mode++){
   child.value.s="unknownHardware";
   child.mode=mode;
   report231=0xd1000000|(state<<16)|(3<<19);
   select235(&child,state);
   unsigned raw=state?11:mode==0?0x7b:mode==1?0x1b:0x3b;
   assert(hes_config_sample243()==(0x400|(state<<7)|raw));
   child.value.s="standardBringup";
   select235(&child,state);
   assert(hes_config_sample243()==(0x442|(state<<7)));
  }
 }
 report231=0;
 assert(hes_config_sample243()==0);
}
'''
with tempfile.TemporaryDirectory() as d:
    subprocess.run(['xcrun','clang++','-std=c++17','-DHES_PHASE243','-x','c++','-','-o',d+'/config243'],input=case,text=True,check=True)
    subprocess.run([d+'/config243'],check=True)
print('D243 C3 original configuration, fallback and service state passed')
case=r'''
#include <cassert>
#include <cstdint>
#include <cstring>
#define OSDynamicCast(T,o) (o)
constexpr unsigned kIOServiceInactiveState=4;
struct IOService{
 const char *name;
 IOService *next;
 unsigned state=0;
 bool valid=true;
 unsigned getState(){return state;}
 bool metaCast(const char *s){return !strcmp(s,name);}
 bool getProperty(const char *){return metaCast("IOUSBDeviceInterface");}
 struct Iter{
  IOService *c;
  bool valid;
  IOService *getNextObject(){auto x=c;c=nullptr;return x;}
  bool isValid(){return valid;}
  void release(){delete this;}
 };
 Iter *getClientIterator(){return new Iter{next,valid};}
};
static unsigned trace236;
''' + src.split('static unsigned trace236;')[1].split('#endif')[0]+r'''
int main(){
 uint32_t r[452]={};
 assert(!running236(nullptr)&&!running236(r));
 r[72]=0x33313130u;
 for(unsigned i=0;i<8;++i){
  trace236=0;
  r[449]=(i&3)<<30;r[451]=(i>>2)<<22;
  assert(running236(r)==(i==2));
  assert(bool(hes_transport236()&16)==(i==2));
 }
 r[449]=~0u;assert(!running236(r));
 IOService mux{"AppleUSBDeviceMux",nullptr},iface{"IOUSBDeviceInterface",&mux},cfg{"IOUSBDeviceConfigurator",&iface},root{"controller",&cfg};
 trace236=0;inspect236(&root,0);assert(trace236==0x7e0);
 mux.state=4;root.valid=false;
 trace236=0;inspect236(&root,0);assert(!(trace236&128)&&(trace236&2048));
}
'''
with tempfile.TemporaryDirectory() as d:
    subprocess.run(['xcrun','clang++','-std=c++17','-fsanitize=address,undefined','-x','c++','-','-o',d+'/transport'],input=case,text=True,check=True)
    subprocess.run([d+'/transport'],check=True)
print('D243 transport state and client hierarchy passed')
case=r'''
#include <cassert>
bool gIOPowerPlane;
using IOReturn=int;
using IOPMPowerFlags=unsigned long;
struct IOService{
 bool joined=false;
 unsigned level=0;
 bool inPlane(bool){return joined;}
 unsigned getPowerState(){assert(joined);return level;}
 virtual unsigned long initialPowerStateForDomainState(unsigned long f){return f;}
 virtual int setPowerState(unsigned long l,IOService*){return l+1;}
 virtual int powerStateWillChangeTo(unsigned long,unsigned long l,IOService*){return l+2;}
 virtual int powerStateDidChangeTo(unsigned long,unsigned long l,IOService*){return l+3;}
};
using AppleUSBXDCI=IOService;
#define HES_RECORD_PM243(x) ((void)0)
#define HES_PHASE243
#define HES_BEGIN_PM243(x) bool firstPower=(x)!=0
unsigned powerMarks,sideMarks;
void hes_live243(unsigned n,unsigned v){
 assert(n==13 || n==14); sideMarks=sideMarks*256+n*16+v;
}
void hes_checkpoint243(unsigned n){powerMarks=powerMarks*256+n;}
#define HES_END_PM243(x) ((void)0)
''' + src.split('#ifdef HES_PM237')[1].split('#endif')[0] + r'''
struct Test:AppleUSBXDCI{
''' + src.split('#ifdef HES_PM237')[2].split('#endif\n#ifdef HES_TRACE227')[0] + r'''
};
int main(){
 Test c; IOService p;
 for(unsigned i=0;i<128;i++){
  gIOPowerPlane=i&1;p.joined=i&2;c.joined=i&4;c.level=i>>3;
  pm237=0;sample237(&c,&p);
  unsigned expect=2048;
  if(i&1)expect|=i&7;
  if((i&5)==5)expect|=(c.level>6?7:c.level)<<8;
  assert(hes_transport237()==expect);
 }
 pm237=0;assert(c.initialPowerStateForDomainState(7)==7);
 assert(c.setPowerState(0,&c)==1 && pm237==24);
 assert(!powerMarks && c.setPowerState(2,&c)==3 && powerMarks==0x191a);
 assert(c.powerStateWillChangeTo(0,2,&c)==4);
 assert(c.powerStateDidChangeTo(0,2,&c)==5 && pm237==248 && powerMarks==0x191a25);
 assert(sideMarks==0xd1e2);
 assert(c.powerStateDidChangeTo(0,1,&p)==4 && sideMarks==0xd1e2);
}
'''
with tempfile.TemporaryDirectory() as d:
    subprocess.run(['xcrun','clang++','-std=c++17','-fsanitize=address,undefined','-x','c++','-','-o',d+'/pm'],input=case,text=True,check=True)
    subprocess.run([d+'/pm'],check=True)
print('D243 power plane and callback forwarding passed')
case=r'''
#include <cassert>
bool gIOPowerPlane;
#define HES_PHASE243
unsigned entries;
void hes_checkpoint243(unsigned n){assert(n==0x15);++entries;}
constexpr int kIOReturnSuccess=0;
struct IOService{
 unsigned flags,calls;
 bool inPlane(bool){return flags&2;}
 unsigned getPowerState(){return flags&4;}
 int makeUsable(){++calls;return flags&8;}
};
''' + src.split('#ifdef HES_USABLE238')[1].split('#endif\nstatic unsigned history232')[0] + r'''
int main(){
 for(unsigned f=0;f<16;f++)for(unsigned state=0;state<8;state++)
 for(unsigned t=0xd4;t<=0xd7;t++)for(unsigned c=0;c<64;c++){
  entries=0;IOService child{f,0};
  gIOPowerPlane=f&1;
  bool eligible=(f&3)==3 && state==3 && t==0xd4 && (c&40)==40;
#ifdef HES_SKIP_USABLE243
  assert(request238(&child,state,t,c)==(eligible && (f&4)?1:0));
  assert(child.calls==0 && entries==(eligible && !(f&4)));
#else
  assert(request238(&child,state,t,c)==(!eligible?0:(f&4)?1:(f&8)?3:2));
  assert(child.calls==(eligible && !(f&4)) && entries==child.calls);
#endif
 }
}
'''
with tempfile.TemporaryDirectory() as d:
    subprocess.run(['xcrun','clang++','-std=c++17','-x','c++','-','-o',d+'/usable'],input=case,text=True,check=True)
    subprocess.run([d+'/usable'],check=True)
    subprocess.run(['xcrun','clang++','-std=c++17','-DHES_SKIP_USABLE243','-x','c++','-','-o',d+'/control'],input=case,text=True,check=True)
    subprocess.run([d+'/control'],check=True)
print('D243 32768 active and 32768 no-request control cases passed')
