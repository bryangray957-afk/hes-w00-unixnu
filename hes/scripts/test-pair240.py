from pathlib import Path
import subprocess
import tempfile
src=Path('hes/display/reason240.inc').read_text()
start=src.index('auto params=')
body=src[start:src.index('}else trial240=4;',start)+len('}else trial240=4;')]
code=r'''
#include <cassert>
int main(){
    const unsigned expected[]={0x1111,0x1211,0x2111,0x4111,0x211};
    for(unsigned mode=0;mode<5;mode++){
        unsigned dwc[520]{},trial240=17,old=5,high=0,ctrl=1,saved=1;
        dwc[448]=old;
        dwc[513]=1; dwc[514]=2; dwc[517]=3; dwc[518]=4;
        if(mode==3)dwc[519]=0x400;
        bool pair=false;
        auto idle=[](){return true;};
        auto sync=[&](){
            if(mode==4 && dwc[514]==512)dwc[514]=2;
            if(dwc[517]==0x2000500){
                assert(dwc[448]==high);
                assert(dwc[514]==512 && dwc[518]==512);
                pair=true;
                if(mode==1)dwc[513]=0;
                if(mode==2)dwc[517]=0;
            }
        };
''' + body + r'''
        }
        assert(dwc[448]==old);
        assert(pair==(mode<3));
        assert(trial240==expected[mode]);
        assert(dwc[513]==1 && dwc[514]==2 && dwc[517]==3 && dwc[518]==4);
        assert(!dwc[515] && dwc[519]==(mode==3?0x400:0));
    }
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'pair'
    subprocess.run(['clang++','-std=c++17','-x','c++','-','-o',str(exe)],input=code,text=True,check=True)
    subprocess.run([str(exe)],check=True)
print('D240 paired EP0 checks passed')
