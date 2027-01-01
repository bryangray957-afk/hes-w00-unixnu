#pragma once
// Follow only the primary timer's confirmed rate. Bound sysctl reads even
// when several compositor slots wake together or the query fails.
struct HesCaCadence {
    std::atomic<uint32_t> active{0};
    std::atomic<uint64_t> sampled{0};
    static constexpr bool supported(uint32_t hz){
        return hz==60 || hz==90 || hz==120 || hz==165 || hz==185 || hz==240;
    }
    struct Starts {
        // The native slot can backdate beganNs to its last wake request.
        // Measure lateness against actual updates to avoid spending the
        // same credit twice. No credit persists across a pause or fallback.
        std::atomic<uint64_t> newest{0},previous{0};
        void begin(uint64_t now,bool hardware){
            const uint64_t prior=newest.exchange(hardware?now:0,std::memory_order_relaxed);
            previous.store(hardware?prior:0,std::memory_order_release);
        }
        uint64_t credit(uint64_t start,uint64_t now) const {
            const uint64_t a=previous.load(std::memory_order_acquire);
            const uint64_t b=newest.load(std::memory_order_relaxed);
            constexpr uint64_t period=(1000000000ull+164)/165;
            if(!a || a>=start || b<start || b>now || b-a<=period ||
               b-a>2*period+period/4 || now-b>=period)return 0;
            const uint64_t delta=b-a-period;
            const uint64_t advance=delta>700000?700000:delta;
            return b-start<advance ? advance-(b-start) : 0;
        }
    };
    template<class Read> uint32_t rate(uint64_t now,Read read){
        const uint32_t hz=active.load(std::memory_order_relaxed);
        auto then=sampled.load(std::memory_order_relaxed);
        if(then && now>=then && now-then<(hz?100000000ULL:1000000000ULL))return hz;
        if(!sampled.compare_exchange_strong(then,now,std::memory_order_relaxed))return hz;
        const uint32_t value=read();
        if(!supported(value))return hz;
        active.store(value,std::memory_order_relaxed);
        return value;
    }
    // 'grid' is a requested wakeup, not a measurement of a physical TE.
    // A two-tick gap after a late render must not become the next period.
    static double wake(double grid,uint64_t nowNs,uint64_t beganNs,double estimate,
                       uint32_t hz,std::atomic<uint64_t> &fired,const Starts *starts=nullptr){
        const bool fixed=supported(hz);
        const double period=fixed ? 1.0/hz : estimate;
        if(!(period>=1.0/240.0-0.0002 && period<=1.0/60.0+0.0005) ||
           !beganNs || nowNs<beganNs || !(grid>0.0))return grid;
        const double start=double(beganNs)*1e-9;
        const double now=double(nowNs)*1e-9;
        if(now-start>3.0*period || !(grid>now))return grid;
        // Spend 1/5 of a high-Hz period on early CPU work only when
        // CA would otherwise wait for a later tick. Never delay its grid.
        const bool late=fixed && hz>=120 && grid-start>1.5*period;
        const uint64_t credit=starts && hz==165 && !late?starts->credit(beganNs,nowNs):0;
        const double advance=late ? period*0.2 : 0.0005+double(credit)*1e-9;
        const double due=start+period-advance;
        if(now<due)return due<grid ? due : grid;
        // Limit forced immediate re-entry to one per external update.
        if(fixed){
            auto old=fired.load(std::memory_order_relaxed);
            if(old>=beganNs || !fired.compare_exchange_strong(old,beganNs,std::memory_order_relaxed))
                return grid;
        }
        return now;
    }
};
