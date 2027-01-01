// Relative timestamp model, with a deliberately unrelated and wrapping HW clock.
#include "../display/HesDpuCadence.h"
#include "../display/HesBlankPace.h"
#include <cassert>
#include <initializer_list>
#include <cstdio>
using hesdpu::LatchPace;
struct Model {
    LatchPace pace{};
    uint64_t t=1000000000;
    unsigned seed=1;
    unsigned next(){seed=1664525*seed+1013904223;return seed;}
    uint64_t error=0,callbacks=0;
    unsigned worst=0,shorts=0,longs=0;
    unsigned hz=120;
    uint64_t edge() const {return t*hz/1000000000ull;}
    unsigned stamp() const{return unsigned(0xffff0010ull+edge()*19200000ull/hz);}
    void sample(){pace.observe(stamp(),t,t+1000,hz);}
    void simulate(bool adapt,unsigned phase,unsigned jitter){
        t+=phase*1000;
        for(unsigned i=0;i<10000;i++){
            seed=(i+13u)*0x1cabdd35u; // identical render and jitter inputs for both traces
            // Skip one to two refreshes while the next frame is rendered.
            t+=uint64_t(1500+next()%14700)*1000;
            unsigned start=stamp();
            uint64_t goal=((edge()+1)*1000000000ull+hz-1)/hz;
            unsigned credits=6;
            // On HD224 the CTL flush bit often remains set up to TE.
            // The original policy therefore takes the unpaired branch.
            (void)next();
            for(unsigned tries=0;tries<40;tries++){
                sample();
                if(start!=stamp())break;
                unsigned delay=pace.delay(t+2000,adapt,credits,hz);
                assert(delay>=180 && delay<=3800);
                if(delay<1000){assert(credits);--credits;++shorts;}
                if(delay>1000){assert(adapt);++longs;}
                t+=uint64_t(delay+5+(next()%(jitter+1)))*1000;
                ++callbacks;
            }
            assert(t>=goal && t-goal<3000000);
            unsigned lag=unsigned(t-goal)/1000;
            error+=lag;if(lag>worst)worst=lag;
        }
    }
};
int main(){
    static_assert(hesdpu::timing::active(60) && !hesdpu::timing::high(60));
    static_assert(hesdpu::timing::latchLimit(60)==66666668ull &&
                  hesdpu::timing::latchLimit(165)==50000000ull);
    static_assert(hesdpu::timing::matches(320000,60) &&
                  !hesdpu::timing::matches(116364,60));
    HesBlankPace blank{};
    assert(!blank.defer(1,100) && !blank.tick(true,101));
    assert(!blank.defer(2,110) && !blank.defer(2,111));
    assert(blank.defer(3,112) && !blank.tick(true,459));
    assert(blank.tick(true,460) && !blank.defer(3,460));
    assert(blank.defer(4,461) && blank.tick(false,462) && !blank.defer(4,462));
    assert(!blank.tick(true,500) && !blank.defer(5,501));
    assert(blank.defer(6,502) && blank.tick(true,1));
    assert(!blank.defer(6,1) && blank.defer(7,2));
    blank={};
    assert(!blank.tick(false,10) && !blank.defer(7,10));
    puts("HES confirmed dark pacing, retry, wake, reset and clock discontinuity OK");
    LatchPace p{};
    assert(p.delay(1,true,6)==1000);
    constexpr uint64_t first=9000000;
    p.observe(~0u-50000,first,first+20);
    p.observe(109999,first+900000,first+901000);
    assert(p.lo==first && p.hi==first+901000);
    assert(p.justAdvanced(~0u-50000,first,first+901000,120));
    assert(!p.justAdvanced(~0u-50000,first,first+901000,165));
    assert(!p.justAdvanced(~0u-50000,first+900001,first+901000,120));
    assert(!p.justAdvanced(~0u-50000,first,first+1150001,120));
    assert(!p.justAdvanced(~0u-50000,first,first+899999,120));
    assert(!p.justAdvanced(109999,first,first+901000,120));
    assert(!p.justAdvanced(109999-320000u,first,first+901000,120));
    assert(p.justAdvanced(109999-320000u,first,first+901000,60));
    assert(p.justAdvanced(109999-116364u,first,first+901000,165));
    auto check=[&](uint64_t age,bool known,unsigned credits=6){
        uint64_t now=first+age;
        p.observe(109999,now,now+5);
        return p.delay(now+10,known,credits);
    };
    assert(check(1000000,true)==3800 && check(1001000,false)==1000);
    assert(check(7200000,true)==1033 && check(7900000,false)==400 && check(7950000,false,0)==1000);
    assert(p.delay(first+8220000,true,6)==1000); // preempted
    assert(check(8900000,true)==1000);
    p.observe(42,100,101);assert(!p.hi);
    p.observe(43,200,202);assert(!p.hi);
    p.observe(43,4000000,3999999);assert(!p.last);
    p.observe(~0u,5000000,5000010);assert(!p.last);
    p.observe(42,6000000,6300000);assert(!p.last);
    p.observe(42,7100000,7100001);p.observe(160042,45000000,45000001);assert(!p.hi);
    p.observe(320042,49000000,49000001);assert(!p.hi);
    p.observe(480042,49600000,49600001);assert(p.hi);
    p.observe(480042,59000000,59000001);assert(!p.hi);
    for(unsigned hz:{120u,165u})for(unsigned jitter:{0u,40u,140u,350u}){
        Model base,trial;base.hz=trial.hz=hz;
        base.simulate(false,1300,jitter);trial.simulate(true,1300,jitter);
        printf("HES pacing model %uHz jitter=%u us, mean lag %llu -> %llu us, callbacks %llu -> %llu, worst %u -> %u us\n",
               hz,jitter,base.error/10000,trial.error/10000,base.callbacks,trial.callbacks,base.worst,trial.worst);
        assert(trial.shorts && trial.longs && trial.error<base.error && trial.callbacks<=base.callbacks);
    }
}
