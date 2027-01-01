"""Exercise the actual HES first-reset override against a halted controller."""
from pathlib import Path
import subprocess
import tempfile

src=Path("hes/usb/HesXdci.cpp").read_text()
state=src[src.index("static hesusb::Stock243 stock243"):src.index("#endif\nclass QcomDwc3Xdci")]
hook=src[src.index("    IOReturn XDCI_CONTROLLER_RESET() override"):src.index("#endif\n    bool XDCI_KEEP_CONFIGURATIONS")]
timer='__asm__ volatile("mrs %0, cntfrq_el0" : "=r"(hz));'
assert hook.count(timer)==1
hook=hook.replace(timer,"hz=1000000;")
case=r'''
#define main stock_host_main
#include "test-stock243.cpp"
#undef main
#include "reset_time243.h"
using IOReturn=int;
enum {kIOReturnSuccess=0,kIOReturnIOError=1,kIOReturnTimeout=2};
static unsigned resetTrace243,steps;
static unsigned live=0;
void hes_live243(unsigned field,unsigned value){assert(field==2 && live==0);live=value;}
void hes_checkpoint243(unsigned n){steps|=1u<<n;}
static hesusb::ResetTime243 resetTime243;
static uint64_t ticks;
uint64_t counter243(){return ticks+=100000;}
''' +state+ r'''
struct AppleUSBXDCI {
    int rc=0;
    unsigned calls=0;
    bool inactive=false,busy=false;
    bool isInactive(){return inactive;}
    virtual int XDCI_CONTROLLER_RESET(){
        ++calls;
        if(busy)Board::active->d[449]=1u<<30;
        return rc;
    }
};
struct Driver : AppleUSBXDCI {
''' +hook+r'''
};
int main(){
    for(int i=0;i<10;i++){
        resetTime243={};resetTrace243=0;ssPhoto243=0;steps=0;live=0;
        Board b(i==9);
        Driver driver;
        if(i==8){
            assert(hes_ss_arm243(&b.board,10)==0xc003400a && !ssPhoto243);
            continue;
        }
        if(i!=7)assert(!hes_ss_arm243(&b.board,11));
        driver.inactive=i==6;
        driver.busy=i==1 || i==3;
        driver.rc=(i==1 || i==2)?kIOReturnTimeout:(i==5?7:0);
        auto before=b;
        auto result=driver.XDCI_CONTROLLER_RESET();
        assert(driver.calls==1);
        unsigned want=(1u<<8)|(1u<<9)|(1u<<(i==1 || i==2 ? 10 : i==5 ? 13 : 11));
        if(i==0 || i==4 || i==9)want|=1u<<12;
        if(i==3)want|=1u<<13;
        assert(steps==(want|(1u<<31)));
        assert(live==(i==9?0xfffu:i==0 || i==4?0xbffu:0u));
        if(i==0 || i==4 || i==9){
            assert(!result && hes_reset_trace243()==5);
            assert(hes_reset_photo243()==(i==9?0xbfffffffu:0xbfbffbffu));
            assert(b.d[449]==0x10f00000 && b.d[64]==14 && b.d[128]==0);
            if(i==4){
                b.d[64]=0;
                assert(!driver.XDCI_CONTROLLER_RESET() && driver.calls==2 && !b.d[64]);
                assert(hes_reset_photo243()==0xbfbff009);
            }
        }else{
            if(i==1 || i==2){
                assert(result==kIOReturnTimeout && hes_reset_trace243()==(i==1?19:35));
                assert(hes_reset_photo243()==0xbfbffbff);
            }else if(i==3){
                assert(result==kIOReturnIOError && hes_reset_trace243()==5);
                assert(hes_reset_photo243()==0xc1202000u);
            }else assert(result==driver.rc);
            if(driver.busy)before.d[449]=1u<<30;
            assert(!std::memcmp(b.d,before.d,sizeof(b.d)));
        }
        assert(!std::memcmp(b.q,before.q,sizeof(b.q)));
        assert(!std::memcmp(b.ref,before.ref,sizeof(b.ref)));
        assert(!std::memcmp(b.link,before.link,sizeof(b.link)));
        b.clean();
    }
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe=tmp+"/reset"
    subprocess.run(["xcrun","clang++","-std=c++17","-Ihes/usb","-Wall","-Wextra",
                    "-Werror","-fsanitize=address,undefined","-x","c++","-","-o",exe],
                   input=case,text=True,check=True)
    subprocess.run([exe],check=True)
print("D243 BF native reset hook, 10 cases including timeout, clean return and repeated reset passed")
