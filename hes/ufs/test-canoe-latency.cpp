#include "canoe_latency.h"
#include <cassert>
#include <cstdio>
using namespace hesufs;
int main(){
    CanoeLatency l;
    uint64_t slot=0;
    l.hint=844;
    for(unsigned n=0;n<100;n++){
        l.set(slot,true);
        assert(slot==844 && l.stats[l.active]==44);
        l.set(slot,false);
        assert(!slot && !l.stats[l.active]);
    }
    assert(l.stats[l.windows]==100);
    assert(l.delayUs(3,true)==1 && l.delayUs(4,true)==44);
    assert(l.delayUs(31,false)==4 && l.delayUs(32,false)==44);
    assert(l.delayUs(63,true)==44 && l.delayUs(64,false)==1000);
    // Deep requests sleep for the completion interrupt from the first check;
    // shallow queues and polled waits keep the short checks.
    assert(l.delayUs(0,true,5)==1 && l.delayUs(0,true,6)==44);
    assert(l.delayUs(0,false,6)==1 && l.delayUs(0,true,16)==44);
    assert(l.delayUs(100,true,6)==44 && l.delayUs(100,false,0)==1000);
    puts("UFS WFE acquire, release and CQ deadlines OK");
}
