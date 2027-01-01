from pathlib import Path
import subprocess
src=Path("hes/display/reason197.inc").read_text()
body=src[src.index("                                        unsigned session=0;"):src.index("                                        trial197|=session<<4;")]+ "trial197|=session<<4;"
code=r'''
#include <cassert>
int main(){
    constexpr unsigned want[]={17,33,49,65,1,1,1,20,19};
    for(unsigned mode=0;mode<9;mode++){
        unsigned wrapper[1024]{},dwc[449]{},trial197=0,calls=0;
        const unsigned old=0x800005,high=old&~7u,seen=high;
        dwc[448]=high;
        auto &h=wrapper[0x810/4];
        const unsigned base=0x10000008,valid=1u<<20;
        h=mode==4?0:base;
        if(mode==5)wrapper[0x808/4]=1;
        if(mode==6)wrapper[0x830/4]=1<<24;
        auto idle=[&](){return mode!=7 || !calls;};
        auto sync=[&](){
            if(dwc[448]==old){
                if(mode==8)dwc[448]=high;
                return;
            }
            if(++calls==1){
                assert(h==(base|valid));
                if(mode==1)h=base;
                if(mode==3)h^=4;
            }else{
                assert(calls==2 && h==base);
                if(mode==2)h|=valid;
            }
        };
''' + body + r'''
        assert(trial197==want[mode]);
        if(mode>=4 && mode<=6)assert(!calls);
        if(mode==0)assert(h==base && dwc[448]==old);
    }
}
'''
out='private/d197-work/session-test'
subprocess.run(['xcrun','clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-x','c++','-','-o',out],input=code,text=True,check=True)
subprocess.run([out],check=True)
print('D197 9 session cases passed')
