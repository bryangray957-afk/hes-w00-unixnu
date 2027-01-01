from pathlib import Path
import subprocess,tempfile
src=Path('hes/display/reason243.inc').read_text()
code='#include <stdint.h>\n#include <cassert>\n'+src[src.index('struct HesPinned243'):src.index('    static unsigned once;')]+'''
int main(){
    uint64_t pages[6]={0x80000000,0x80001000,0x80002000,0x80003000,0x80004000,0xffffff000ULL};
    HesPinned243 p;
    for(unsigned i=0;i<6;i++){
        auto saved=pages[i];
        uint64_t errors[]={0,0x7ffff000,1ULL<<36,saved+1,pages[(i+1)%6]};
        for(auto bad:errors){
            pages[i]=bad;
            assert(!p.open(pages) && !p.contains(bad));
        }
        pages[i]=saved;
        assert(p.open(pages) && !p.open(pages));
        pages[i]=0;
        assert(p.contains(saved) && !p.contains(0));
        p.close();
        assert(!p.contains(saved));
        pages[i]=saved;
    }
}
'''
with tempfile.TemporaryDirectory() as d:
    exe=d+'/check'
    subprocess.run(['clang++','-std=c++17','-x','c++','-','-o',exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print('D243 page boundary and lifetime tests passed')
