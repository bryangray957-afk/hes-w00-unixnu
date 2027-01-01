#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include "../gpu/HesCaCadence.h"

int main(){
    HesCaCadence panel;
    unsigned calls=0, answer=55;
    auto sample=[&](){++calls;return answer;};
    constexpr uint64_t t=4000000000ull;
    assert(panel.rate(t,sample)==0);
    answer=165;
    assert(!panel.rate(t+1000000,sample) && calls==1);
    assert(panel.rate(t+1000000000,sample)==165 && calls==2);
    for(unsigned i=0;i<2000;++i)assert(panel.rate(t+2000000000ull+i*6500000ull,sample)==165);
    assert(calls>2 && calls<143);
    answer=185;assert(panel.rate(t+16000000000ull,sample)==185);
    answer=90;assert(panel.rate(t+16001000000ull,sample)==185);
    assert(panel.rate(t+16100000000ull,sample)==90);
    answer=0;assert(panel.rate(t+16200000000ull,sample)==90);
    {
        HesCaCadence::Starts starts;
        std::atomic<uint64_t> fired{0};
        constexpr uint64_t p=6060607;
        starts.begin(t,true);
        assert(!starts.credit(t,t));
        const auto b=t+p+880000;
        starts.begin(b,true);
        assert(starts.credit(b,b)==700000);
        assert(starts.credit(b-450000,b)==250000);
        assert(!starts.credit(b-700000,b) && !starts.credit(b,b+p));
        const double grid=b*1e-9+1./165;
        assert(std::abs(HesCaCadence::wake(grid,b,b,0,165,fired,&starts)-(grid-.0012))<1e-9);
        assert(HesCaCadence::wake(grid-.002,b,b,0,165,fired,&starts)==grid-.002);
        assert(std::abs(HesCaCadence::wake(grid,b,b,0,120,fired,&starts)-grid)<1e-9);
        const auto now=b+p-600000;
        assert(HesCaCadence::wake(grid,now,b,0,165,fired,&starts)==now*1e-9);
        assert(HesCaCadence::wake(grid,now,b,0,165,fired,&starts)==grid);
        uint64_t last=b;
        for(uint64_t gap:{33333333ull,40000000ull,16666667ull,6000000ull}){
            starts.begin(last+=gap,true);
            assert(!starts.credit(last,last));
        }
        starts.begin(last+=p+500000,false);
        starts.begin(last+=p+500000,true);
        assert(!starts.credit(last,last));
    }
    std::atomic<uint64_t> fired{0};
    auto wake=[&](double grid,uint64_t now,uint64_t start,double dt,unsigned hz){
        return HesCaCadence::wake(grid,now,start,dt,hz,fired);
    };
    for(unsigned hz:{60u,90u,120u,165u,185u,240u}){
        fired.store(0);
        const double period=1./hz, late=4.+2*period, early=4.+period/2;
        const double target=4.+period-(hz>=120?period*0.2:0.0005);
        for(double estimate:{0.,period,period*2,period*3,1./60.}){
            assert(std::abs(wake(late,t,t,estimate,hz)-target)<1e-9);
            assert(wake(early,t,t,estimate,hz)==early);
        }
        const auto after=t+uint64_t(period*1e9);
        assert(std::abs(wake(late,after,t,period,hz)-after*1e-9)<1e-9);
        assert(wake(late,after,t,period,hz)==late);
        assert(wake(5.,t+100000000,t,period,hz)==5.);
        assert(wake(0.,t,t,period,hz)==0.);
        assert(wake(late,t,t+1,period,hz)==late);
        assert(wake(late,t,0,period,hz)==late);
    }
    // No confirmed rate: preserve the old per-display behavior.
    assert(wake(4.1,t,t,0,0)==4.1);
    assert(std::abs(wake(4.1,t,t,1./120,0)-(4.+1./120-0.0005))<1e-9);
    assert(wake(4.1,t,t,1./55,55)==4.1);
    puts("HES primary clock: 60/90/120/165/185/240 Hz, no double-period learning, one immediate wake, idle and fallback OK");
}
