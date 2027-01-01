"""Run the publication block with the actual mapped pointer and failure cases."""
from pathlib import Path
import tempfile,subprocess
s=Path('hes/display/reason243.inc').read_text()
a=s.index('    if(u.state==0x37 && dwc && stageHs243==3)')
assert s.index('u.probe<')<a<s.index('const char *classes[]')
assert s.count('hes_publish_dwc3(')==2
body=s[a:s.index('\n    }\n#endif',a)+6]
cpp='''
#include <cstdint>
#include <cassert>
#define HES243_HOST 1
unsigned calls,fences;
volatile uint32_t *expected;
unsigned hes_publish_dwc3(unsigned *detail,volatile uint32_t *(*get)()){
    assert(fences==1 && get()==expected && get()!=nullptr);
    ++calls;*detail=24;return 8;
}
void run(unsigned stageHs243,unsigned state,volatile uint32_t *dwc){
    struct {unsigned state;} u{state};
    auto sync=[](){++fences;};
    unsigned nubStage243=0,detail243=0;
    calls=fences=0;expected=dwc;
''' + body + '''
    bool ready=state==0x37 && dwc && stageHs243==3;
    assert(calls==unsigned(ready) && fences==(ready?2u:0u));
    assert(nubStage243==(ready?8u:0u) && detail243==(ready?24u:0u));
}
int main(){
    uint32_t first=0,second=0;
    for(unsigned stage=0;stage<5;stage++)
        for(unsigned i=0;i<256;i++){run(stage,i,nullptr);run(stage,i,&first);run(stage,i,&second);}
}
'''
with tempfile.TemporaryDirectory() as d:
    exe=d+'/order'
    subprocess.run(['xcrun','clang++','-std=c++17','-Wall','-Werror','-x','c++','-','-o',exe],input=cpp,text=True,check=True)
    subprocess.run([exe],check=True)
print('D243 3840 HS status, stage and pointer combinations passed')
