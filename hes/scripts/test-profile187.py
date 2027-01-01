"""Exercise the actual D187 profile predicate without device access."""
from pathlib import Path
import subprocess

source = (Path(__file__).parents[1]/"display/reason187.inc").read_text()
predicate = source[source.index("const bool inactivePair"):source.index("fw=arg(")]
test = """
#include <cassert>
bool blockedByProfile(unsigned retained, unsigned modes) {
    bool blocked=true;
""" + predicate + """
    return blocked;
}
int main() {
    constexpr unsigned r=0x52001001u, m=0x54849849u;
    assert(!blockedByProfile(r,m));
    for(unsigned i=0;i<32;i++) {
        assert(blockedByProfile(r^(1u<<i),m));
        assert(blockedByProfile(r,m^(1u<<i)));
    }
    assert(!blockedByProfile(0x52000000,0x54043043));
    assert(blockedByProfile(0x52000000,0x54041043));
    assert(blockedByProfile(0x52000000,0x54043041));
    assert(blockedByProfile(~0u,~0u));
}
"""
binary = Path("private/d187-work/test-profile")
subprocess.run(["xcrun","clang++","-std=c++17","-Wall","-Werror","-x","c++","-","-o",binary],input=test,text=True,check=True)
subprocess.run([binary],check=True)
print("D187 profile and 64 single-bit mutations passed")

guard = source[source.index("uint32_t baseline[2]"):source.index("if(!clockPage || !banksOK")]
test = """
#include <cassert>
#include <cstdint>
int main(){
    for(unsigned mode=0;mode<8;mode++){
        alignas(8) uint32_t a[16]={2},b[16]={2};
        volatile uint32_t *bank0=a,*bank2=b;
        bool inactivePair=true;
        unsigned bankIssue=0;
        struct {unsigned failure=0;} routes;
        auto sync=[](){};
""" + guard + """
        if(mode==0)bank0=nullptr;
        if(mode==1)b[9]=3u<<16;
        if(mode==2)a[11]=3u<<16;
        if(mode==3)b[12]=~0u;
        if(mode==4)a[0]=1;
        if(mode<5){
            assert(!banksOK(0) && routes.failure==128);
            assert(bankIssue==(0x10000u | (unsigned[]){1,0xc00,12,0xa00,8}[mode]));
            continue;
        }
        assert(banksOK(0));
        if(mode==5){b[0]=4;assert(!banksOK(1) && bankIssue==0x21000);continue;}
        assert(banksOK(1));
        if(mode==6){a[0]=4;assert(!banksOK(2) && bankIssue==0x30010);continue;}
        assert(banksOK(2) && !routes.failure);
    }
}
"""
subprocess.run(["xcrun","clang++","-std=c++17","-Wall","-Werror","-fsanitize=address,undefined","-x","c++","-","-o",binary],input=test,text=True,check=True)
subprocess.run([binary],check=True)
print("D187 runtime guard: 8 cases passed")
