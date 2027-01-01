"""Run the actual HES data command/MCQ parser and the RAM-only media fixture."""
from pathlib import Path
import subprocess
import tempfile

here=Path(__file__).resolve().parent
mock=(here/'test-canoe-mcq.cpp').read_text().split('struct Feed {')[0]
source=r'''
using C=hesstore::DataCommand;
''' + (here/'test-canoe-controller.inc').read_text() + r'''
int main(){
    for(unsigned fault=0;fault<16;++fault){
        DataController io;
        CanoeMcq e;
        unsigned phase=C::Mounted;
        e.macDepth=32;e.extraMem=io.extra;e.extraBus=io.extension;e.dataPhase=&phase;
        assert(e.start(io) && e.rings==8);
        DataFeed f;f.p.clientSlots=32;
        C v{C::Read,120162816},w{C::Fua,120163072},s{C::Sync};
        for(unsigned k=0;k<4;++k)assert(v.append(k,64));
        assert(w.append(7,32));
        for(unsigned i=0;i<24;++i){
            assert(f.p.submitData(v,phase)==15 && f.p.submitData(w,phase)==31 &&
                   f.p.submitData(s,phase)==30);
            if(fault==1)io.status=8;
            if(fault==2)io.status=0x28;
            if(fault==3)io.status=2;
            if(fault>=4 && fault<=6)io.bad=fault;
            if(fault==7)phase=C::Inspect;
            if(fault==8)io.timeout=true;
            if(fault>=9){
                io.residualMode=fault;
                io.status=fault==9?0x28:fault==10?2:fault==11?0:8;
            }
            if((fault>=4 && fault<=8) || (fault>=11 && fault<=14)){
                assert(!e.stream(io,f) && e.failed);break;
            }
            assert(e.stream(io,f) && !io.active && !e.failed);
            if(fault==1 || fault==2 || fault==9 || fault==15){
                assert(f.retries==3 && !f.finished);break;
            }
            assert(f.finished==3*(i+1) && f.errors==((fault==3 || fault==10)?f.finished:0));
            assert(io.reads==i+1 && io.writes==i+1 && io.syncs==i+1);
        }
    }
    puts("MCQ data 4-PRD, ring wrap, high tag, busy, check condition, bad CQ, timeout and gate passed");
}
'''
with tempfile.TemporaryDirectory(prefix='hes-canoe-data-') as d:
    flags=['xcrun','clang++','-std=c++17','-O2','-Wall','-Wextra','-Werror',
           '-Wno-unused-function','-fno-exceptions','-fno-rtti','-I',here]
    exe=Path(d)/'mock'
    subprocess.run([*flags,'-DHES_UFS_DATA','-DHES_BALDUR_DESKTOP','-o',exe,'-x','c++','-'],
                   input=mock+source, text=True,check=True)
    subprocess.run([exe],check=True)
    subprocess.run([*flags,here.parent/'tests/ufs-data.cpp','-o',exe],check=True)
    subprocess.run([exe,'--full'],check=True)
