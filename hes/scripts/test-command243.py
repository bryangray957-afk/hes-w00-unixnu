"""Exercise E2's actual forwarding wrappers without controller hardware."""
import subprocess, tempfile
from pathlib import Path

s=Path('hes/usb/HesXdci.cpp').read_text()
body=s[s.index('    static unsigned &epWindow243'):s.index('    IOReturn XDCI_CONTROLLER_RESET() override')]
src=r'''
#include <cassert>
#include <vector>
#include <cstdlib>
using IOReturn = unsigned;
constexpr unsigned kIOReturnBusy=0xe00002d5;
bool retry,inside,delayed,running;
unsigned pollTrace243,routeSamples;
constexpr unsigned kIOReturnNotReady=0xe00002d8;
unsigned route=8;
unsigned hes_ep_route243(unsigned hi,unsigned lo){assert(!inside && hi==1 && lo==0x100 && !routeSamples++);return route;}
std::vector<unsigned> cells;
void hes_cell243(unsigned row,unsigned value){
 assert(row==cells.size());
 cells.push_back(value);
}
unsigned postReads,resource,result, calls, writes, starts, reads;
std::vector<unsigned> logWords,progress;
void hes_progress243(unsigned stage,bool busy){
 assert(!inside && logWords.size()>=4);
 progress.push_back(stage+(busy?16:0));
}
void hes_live243(unsigned n, unsigned value) {assert(!inside);logWords.push_back(n<<16|value);}
struct AppleUSBXDCI {
 virtual unsigned readReg(unsigned reg){
   assert(reg==0x80c || reg==0x81c);
   if(!inside){
     ++postReads;
     return reg==0x80c?(resource<<16)|6:0;
   }
   ++reads;
   if(result==0xe00002d5)return 0x10406;
   if(reads%4==2)return 0x10002;
   return result || (delayed && reads%4==3) ? 0x10406 : 0x10006;
 }
 virtual void writeReg(unsigned reg,unsigned value){
   assert((reg==0x808 && value==1) || (reg==0x804 && value==0x100) ||
          (reg==0x800 && value==0) || (reg==0x80c && value==0x406u) ||
          (reg==0x81c && value==0x406));
   ++writes;
 }
 virtual IOReturn sendEndpointCommand(int ep,unsigned op,unsigned short param,bool wait,bool ioc,
                                      unsigned hi,unsigned lo,unsigned extra){
   struct Guard{Guard(){assert(!inside);inside=true;} ~Guard(){inside=false;}} active;
   ++calls;
   assert(ep==0 || ep==1);
   assert(op==6 && !param && wait && !ioc && hi==1 && lo==0x100 && extra==0);
   writeReg(0x81c,0x406);
   readReg(0x81c);
   if(readReg(0x80c)&0x400)return result;
   writeReg(0x808,hi);
   writeReg(0x804,lo);
   writeReg(0x800,extra);
   writeReg(0x80c,ioc?0x506:0x406);
   if(calls==3)assert(progress.empty());
   for(int n=0;n<2;++n)assert(readReg(0x80c)==((result || (delayed && !n))?0x10406u:0x10006u));
   return result;
 }
 virtual void opaque353_264454(){
   ++starts;
   assert(sendEndpointCommand(1,6,0,true,false,1,0x100,0)==result);
   unsigned old=calls;
   assert(sendEndpointCommand(0,6,0,true,false,1,0x100,0)==result);
   assert(calls==old+1);
   if(!result && resource<256){
     assert(readReg(0x81c)==0);
     assert(readReg(0x80c)==((resource<<16)|6));
   }
   if(starts==1 && retry)assert(sendEndpointCommand(0,6,0,true,false,1,0x100,0)==result);
 }
};
struct Probe:AppleUSBXDCI{
 struct {bool powered(){return true;} unsigned d[516]={};} stock243;
 bool isInactive(){return false;}
''' + body + r'''
};
int main(int argc,char** argv){
 assert(argc==6);resource=atoi(argv[5]);running=atoi(argv[4]);retry=atoi(argv[2]);delayed=atoi(argv[3]);
 result=strtoul(argv[1],nullptr,0);
 Probe p;
 if(resource==999){
   route=result;
   Probe::epWindow243()=1;
   for(unsigned ep:{0u,0u,1u})
     assert(p.sendEndpointCommand(ep,6,0,true,false,1,0x100,0)==kIOReturnNotReady);
   assert(!reads && !writes && !calls && routeSamples==1 && logWords.size()==1);
   assert(logWords[0]==(0x5e200u|route));
   return 0;
 }
 for(unsigned v=0;v<128;v++){
   auto d=p.stock243.d;
   d[128]=((v&1)<<6)|((v>>6)<<31);
   d[449]=((v&2)<<30)|((v&32)<<25);
   d[451]=(v&4)<<20;d[456]=(v>>3)&3;
   assert(p.epContext243()==(0x8000|v));
 }
 for(unsigned i:{128,449,451,456}){
   p.stock243.d[i]=~0u;assert(!p.epContext243());p.stock243.d[i]=0;
 }
 if(running){p.stock243.d[449]=1u<<31;p.stock243.d[456]=3;}
 p.stock243.d[515]=0x10006;
 assert(p.sendEndpointCommand(0,6,0,true,false,1,0x100,0)==result);
 assert(logWords.empty());
 p.opaque353_264454();
 p.opaque353_264454();
 std::vector<unsigned> expected={running?0xa801au:0xa8000u,0x38005u,0x50000|(result?0x8000|(result&0x7fff):0),
                                 result==kIOReturnBusy?0x80406u:0x80002u};
 if(result!=kIOReturnBusy)expected.insert(expected.end(),{0x40406u,(result || delayed)?0xb0406u:0xb0006u});
 expected.push_back(!result && resource<256?(0x9d680u|(resource&127)):0x9d605u);
 assert(postReads==(!result && resource<256?4u:0u));
 assert(calls==5u+retry && starts==2);
 assert(reads==calls*(result==kIOReturnBusy?2:4));
 assert(writes==calls*(result==kIOReturnBusy?1:5));
 assert(expected==logWords && routeSamples==1);
 unsigned trace=1u<<24|1u<<26|(result?1u<<27:0);
 if(result!=kIOReturnBusy)trace|=1u<<25|(result||delayed?48u:32u)|((result?48u:32u)<<6);
 assert(pollTrace243==trace);
 cells.clear();
 pollTrace243=1u<<25;
 for(unsigned v:{0x400u,0x1000u,0x2000u,0xf400u,0u})Probe::recordRead243(v);
 assert((cells==std::vector<unsigned>{48,33,34,63}));
 assert(pollTrace243==((1u<<25)|48u|(33u<<6)|(34u<<12)|(63u<<18)));
 std::vector<unsigned> bars=result==kIOReturnBusy?std::vector<unsigned>{16}:
    result?std::vector<unsigned>{0,1,18}:std::vector<unsigned>{0,1,delayed?18u:2u,3};
 assert(progress==bars);
}
'''
with tempfile.TemporaryDirectory() as d:
    exe=Path(d)/'command'
    subprocess.run(['xcrun','clang++','-std=c++17','-fsanitize=address,undefined','-x','c++','-','-o',exe],input=src,text=True,check=True)
    for route in range(8):subprocess.run([exe,str(route),'0','0','0','999'],check=True)
    for rc in ('0','0xe00002d5','0xe00002d6'):
        for retry in ('0','1'):
            for delayed in ('0','1'):
                for running in ('0','1'):
                    for resource in (('0','42','255','256') if rc=='0' else ('0',)):
                        subprocess.run([exe,rc,retry,delayed,running,resource],check=True)
print('E2 blocked route and retry, route sample, direct cells, unchanged IOC and wait, stopped control, context, progress, native forwarding, deferred numeric display, retries, pre-read busy and timeout passed')
