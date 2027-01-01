from pathlib import Path
import subprocess
src=Path("hes/display/reason196.inc").read_text()
body=src[src.index('                                if((old&7)==5'):src.index('                            if(issue){routes.failure')]
code=r'''
#include <cassert>
int main(){
    constexpr unsigned expected[]={1,2,3,4,0,4,4};
    for(unsigned mode=0;mode<7;mode++){
        unsigned dwc[449]{},trial196=0,barriers=0,calls=0;
        const unsigned old=0x800005,high=old&~7u;
        dwc[448]=old;
        auto idle=[&](){++calls;return mode!=4 && !(mode==5 && calls==2);};
        auto sync=[&](){
            if(!barriers++){
                assert(dwc[448]==high);
                if(mode==1)dwc[448]=old;
                if(mode==3)dwc[448]^=0x8000;
                if(mode==6)dwc[448]|=4;
            }else{
                assert(dwc[448]==old);
                if(mode==2)dwc[448]=high;
            }
        };
''' + body.rsplit("}",1)[0] + r'''
        assert(trial196==expected[mode]);
        if(mode==0 || mode==1 || mode==4 || mode==6)assert(dwc[448]==old);
        if(mode==3 || mode==5)assert(barriers==1);
    }
}
'''
out='private/d196-work/speed-test'
subprocess.run(['xcrun','clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-x','c++','-','-o',out],input=code,text=True,check=True)
subprocess.run([out],check=True)
print("D196 speed write, readback and restoration tests passed")
