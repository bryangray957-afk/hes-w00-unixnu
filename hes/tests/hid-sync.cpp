#include "../package/HesHidSync.h"
#include <cassert>
#include <cstdio>

int main(){
    using Point=hes::HidSync::Point;
    unsigned out[9]{};
    auto step=[](unsigned i){
        return Point{1000+1000*i,3,1,500+i*23,2,499+i*23,77,200,300,800+i*9,514};
    };
    hes::HidSync h{};
    assert(!h.sample(step(0),out) && !h.sample(step(1),out));
    assert(h.sample(step(2),out)==1);
    assert(out[2]==2000 && out[3]==46 && out[4]==77 && !out[5] && !out[6] && out[7]==18 && out[8]==514);
    for(unsigned n=3;n<7;n++)assert(!h.sample(step(n),out));
    assert(h.sample(step(7),out)==1);
    auto next=step(8);++next.latches;++next.submits;++next.presents;
    assert(h.sample(next,out)==2 && out[5]==1 && out[6]==1 && out[4]==78);
    for(unsigned test=0;test<10;test++){
        h.reset();
        assert(!h.sample(step(0),out) && !h.sample(step(1),out));
        auto p=step(2);
        switch(test){
            case 0:p.generation++;break;
            case 1:p.drops++;break;
            case 2:p.process++;break;
            case 3:p.ms=0;break;
            case 4:p.ms=4600;break;
            case 5:p.latches--;break;
            case 6:p.attempts+=8;break;
            case 7:p.reports=0;break;
            case 8:p.latches++;break;
            case 9:h.reset();break;
        }
        assert(!h.sample(p,out));
    }
    h.reset();
    for(unsigned i=0;i<40;i++){
        auto p=step(i);
        p.attempts=500;p.reports=499;
        assert(!h.sample(p,out));
    }
    puts("HES HID, WindowServer and GPU phase sampling OK");
}
