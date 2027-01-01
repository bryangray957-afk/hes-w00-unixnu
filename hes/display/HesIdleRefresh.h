// HES HD224 command-mode scanout. Only the serialized display work loop
// may call tick() or wake(). Neither changes panel TE or macOS timing.
#pragma once
#include "HesAutoRefresh.h"

namespace hesdpu::refresh {
struct Idle {
    bool enabled=false,slow=false,checking=false,blank=false;
    unsigned hz=120;
    unsigned divider() const {return hz==165?3u:2u;}
    unsigned low() const {return 0x80000000u|divider();}
    unsigned serial=0,touch=0,submits=0,ac=0,a4=0,stamp=0,events=0;
    uint64_t last=0,changed=0,activity=0;
    static constexpr unsigned quietMs=1500,verifyMs=250;

    template<class Bus> void report(Bus &b,unsigned state,unsigned a,unsigned c){
        if(events<16 || !state)b.record("IDLERATE",state,a,c);
        ++events;
    }
    template<class Bus> void wake(Bus &b,uint64_t ms){
        last=ms;
        if(!slow || !b.owned())return;
        const unsigned before=b.config();
        if(before==low())b.set(single);
        const unsigned after=b.config();
        // Never touch a foreign configuration. If the known slow setting
        // did not change, the existing full-edge latch remains mandatory.
        slow=checking=false;
        if(before!=low() || after!=single){
            enabled=false;
            report(b,0,before,after);
            return;
        }
        report(b,hz,unsigned(ms-changed),after);
    }
    template<class Bus> void tick(Bus &b,uint64_t ms,unsigned frames,unsigned inputs,
                                  unsigned ws,bool busy,bool hidden=false){
        if(!enabled && !slow)return;
        const bool changedInput=inputs!=touch || frames!=serial || ws!=submits;
        touch=inputs;serial=frames;submits=ws;
        if(changedInput || busy || !last || ms<last)activity=ms;
        // Background updates are still real swaps. They must not force
        // a full-speed transfer while the backlight is confirmed off.
        // Leave transfer ownership alone during any in-flight operation.
        if(blank && !hidden){
            wake(b,ms);
            blank=slow; // A pending transfer can defer the restore.
            return;
        }
        if(hidden && !blank){blank=true;if(!slow)last=ms;}
        if(hidden && busy)return;
        if(!last || ms<last || (!hidden && (changedInput || busy)) || !enabled){
            wake(b,ms);
            return;
        }
        if(slow){
            if(!checking || ms-changed<verifyMs)return;
            // No wait or extra timer. Verify both counters against the
            // independent TE clock. Handle unsigned wraps in all three.
            if(!b.owned()){enabled=false;return;}
            const unsigned t=b.te(),a=b.ac(),c=b.a4();
            const unsigned dt=t-stamp,da=a-ac,dc=c-a4;
            const auto step=timing::ticks(hz),div=divider();
            const unsigned edges=unsigned((uint64_t(dt)+step/2)/step);
            const auto valid=[&](unsigned n){return n<=64 && div*n+div+1>=edges && div*n<=edges+div+1;};
            if(ms-changed>700 || b.config()!=low() || t==~0u || a==~0u || c==~0u ||
               edges<hz/5 || edges>hz*3/4 || !valid(da) || !valid(dc) ||
               da>dc+1 || dc>da+1 || t!=b.te()){
                enabled=false;
                report(b,0,da,dc);
                wake(b,ms);
                return;
            }
            checking=false;
            report(b,hz/div,edges,(da<<16)|dc);
            return;
        }
        if(ms-last<quietMs)return;
        last=ms;
        if(!b.owned() || b.config()!=single)return;
        stamp=b.te();ac=b.ac();a4=b.a4();
        if(stamp==~0u || ac==~0u || a4==~0u || stamp!=b.te())return;
        b.set(low());
        const unsigned after=b.config();
        if(after!=low()){
            enabled=false;
            report(b,0,single,after);
            return;
        }
        slow=checking=true;
        changed=ms;
    }
};
}
