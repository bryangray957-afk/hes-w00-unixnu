"""Compare the device layout calculation with an independent host reference."""
from pathlib import Path
import subprocess, tempfile
src=Path('hes/display/reason229.inc').read_text()
body=src[src.index('unsigned flags=64;'):src.index('if(reg.instance && reg.usb.provider')]
cpp='''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <set>
int main(){
 for(unsigned gap=0;gap<=6;gap++){
    uint64_t pages[6];
    for(unsigned i=0;i<6;i++)pages[i]=0x80000000ULL+4096*(i+(i>=gap));
    unsigned permutation=0;
    do{
        unsigned layout229,adjacent229;
''' + body + '''
        std::set<uint64_t> unique;
        for(unsigned a=0;a<6;a++){
            unique.insert(pages[a]/16384);
            if(a && gap>0 && gap<6){
                assert(bool(adjacent229&(1u<<(a-1)))==(pages[a-1]+4096==pages[a]));
                assert(bool(adjacent229&(1u<<(a+4)))==(pages[a]+4096==pages[a-1]));
            }
            for(unsigned b=0;b<a;b++)
                assert(bool(layout229&(1u<<(a*(a-1)/2+b)))==(pages[a]/16384==pages[b]/16384));
        }
        if(gap==0 || gap==6)assert((adjacent229&1023)==permutation);
        permutation++;
        assert((adjacent229>>10)==unique.size());
        assert(bool(layout229&32768)==(gap==0 || gap==6));
    }while(std::next_permutation(pages,pages+6));
 }
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe=tmp+'/layout'
    subprocess.run(['xcrun','clang++','-std=c++17','-Wall','-Werror','-x','c++','-','-o',exe],input=cpp,text=True,check=True)
    subprocess.run([exe],check=True)
print('D229 passed 5040 page layouts')
