#pragma once
// Sampled by the existing 1 Hz registry reader. This is an observation,
// never a trigger to reset input, wake a display or complete a GPU fence.
namespace hes {
struct HidSync {
    struct Point {
        unsigned ms, generation, process, attempts, drops, reports, latches;
        unsigned submits, presents, returns, flags;
    } last{}, anchor{};
    unsigned activeAt=0, notedAt=0;
    void reset(){last={};anchor={};activeAt=notedAt=0;}
    // Phase 1: input since the last latch. Phase 2: latches advanced.
    unsigned sample(const Point &p, unsigned *out){
        const Point a=last;
        last=p;
        if(!p.generation || !p.process || !p.latches || !p.ms || p.generation!=a.generation ||
           p.process!=a.process || p.ms<=a.ms || p.ms-a.ms>2500 || p.latches<a.latches ||
           p.attempts<a.attempts || p.reports<a.reports || p.drops!=a.drops ||
           p.submits<a.submits || p.presents<a.presents || p.returns<a.returns){
            anchor={};activeAt=notedAt=0;
            return 0;
        }
        const bool moved=p.latches!=a.latches;
        if(!moved && p.attempts>a.attempts && p.reports>a.reports){
            if(!anchor.ms)anchor=a;
            activeAt=p.ms;
        }
        if(!anchor.ms)return 0;
        unsigned n=p.reports-anchor.reports, queued=p.attempts-anchor.attempts;
        unsigned phase=0;
        // Keep only an already reported stall across a ~60 s quiet gap.
        // Phase 2 means the next latch, not 60 s of continuous input.
        const unsigned expiry=notedAt?75000u:15000u;
        if(p.ms-activeAt<=expiry && (n>queued?n-queued:queued-n)<=2){
            if(moved && notedAt)phase=2;
            if(!moved && activeAt==p.ms && n>=10 && p.ms-anchor.ms>=1900 &&
               (!notedAt || p.ms-notedAt>=5000))phase=1;
        }
        if(phase){
            notedAt=p.ms;
            out[0]=p.ms;out[1]=phase;out[2]=p.ms-anchor.ms;out[3]=n;
            out[4]=p.latches;out[5]=p.submits-anchor.submits;
            out[6]=p.presents-anchor.presents;out[7]=p.returns-anchor.returns;out[8]=p.flags;
        }
        if(moved || p.ms-activeAt>expiry){anchor={};activeAt=notedAt=0;}
        return phase;
    }
};
}
