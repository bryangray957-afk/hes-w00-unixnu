// SPDX-License-Identifier: BSD-2-Clause-Patent
// UniXNU-baldur d8b36024, BaldurScmiCpufreq.cpp. The imported governor
// selects OPPs. CanoePerf remains the only owner of the HES PDP mailbox.
#include HES_BALDUR_CPU_SOURCE
namespace hesfreq {
struct DesktopCpu {
    wuji_scmi_domain domains[2]{};
    wuji_cpufreq_gov gov{};
    uint64_t idle[8]{},stamp=0,press=0;
    uint16_t busy[2]{};
    uint32_t touches=0,latched=0,issued=0;
    bool attempted=false,ready=false;

    // PERF_DESCRIBE_LEVELS can return arbitrary firmware indices. The
    // governor expects an ascending frequency array, not level IDs.
    bool prepare(const hesufs::CanoePerf &perf){
        if(attempted)return ready;
        attempted=true;
        for(unsigned d=0;d<2;d++){
            const auto &src=perf.cpu[d];
            auto &dst=domains[d];
            if(src.count<2 || src.count>WUJI_SCMI_MAX_OPPS)return false;
            for(unsigned j=0;j<src.count;j++){
                unsigned k=dst.opp_count;
                const unsigned khz=src.table[j].khz;
                if(!khz)return false;
                while(k && dst.opp_perf[k-1]>khz){
                    dst.opp_perf[k]=dst.opp_perf[k-1];--k;
                }
                if(k && dst.opp_perf[k-1]==khz)return false;
                dst.opp_perf[k]=khz;
                ++dst.opp_count;
            }
            for(unsigned j=0;j<dst.opp_count;j++)dst.opp_mhz[j]=dst.opp_perf[j]/1000u;
        }
        wuji_cpufreq_gov_init(&gov,3,domains,2);
        // HES supplies its global TSENS peak. Retain the HES 65 C budget
        // and its separate hard stop instead of the donor's trip points.
        gov.tier1_c=65;
        gov.joint_policy=WUJI_CPU_JOINT_DISP_BOOST;
        ready=true;
        return true;
    }

    void measure(uint64_t now,hesufs::CpuDemand &demand){
        uint64_t dt=stamp && now>stamp?now-stamp:0;
        uint64_t ns=0;
        absolutetime_to_nanoseconds(dt,&ns);
        if(dt && ns<2000000)return;
        if(ns>100000000)dt=0;
        uint64_t current[8];
        for(unsigned i=0;i<8;i++)current[i]=baldur_cpu_idle_ticks(int(i));
        wuji_cpufreq_compute_per_cpu_busy(dt,current,idle,nullptr,busy);
        stamp=now;
        demand.peak=(busy[0]>busy[1]?busy[0]:busy[1])/10u;
        for(unsigned d=0;d<2;d++){
            unsigned bit=1u<<d,high=d?700u:550u;
            if(busy[d]>=((demand.clusters&bit)?high-200u:high))demand.clusters|=bit;
            else demand.clusters&=~bit;
        }
    }

    void select(const hesufs::CanoePerf &perf,uint64_t ms,uint64_t inputMs,
                uint32_t jobs,uint32_t frames,int peak,bool restricted,bool asleep,
                unsigned (&khz)[2]){
        if(inputMs && inputMs!=press && inputMs<=ms && ms-inputMs<260u)++touches;
        press=inputMs;
        unsigned flags=WUJI_THERM_ON_BATTERY;
        if(peak>=0)flags|=WUJI_THERM_VALID;
        else flags|=WUJI_THERM_HOLD_COOL;
        if(restricted)flags|=WUJI_THERM_LIMITED;
        if(asleep)flags|=WUJI_THERM_SCREEN_OFF;
        if(frames!=latched)flags|=WUJI_THERM_DISP_ACTIVE;
        latched=frames;issued=jobs;
        for(unsigned d=0;d<2;d++){
            const auto &a=perf.cpu[d];
            const unsigned actual=a.frequency(a.current);
            auto &map=domains[d];
            unsigned i=0;
            while(i+1<map.opp_count && map.opp_perf[i+1]<=actual)++i;
            gov.cur_idx[d]=i;
        }
        uint32_t want[2]{};
        wuji_cpufreq_gov_step_ex(&gov,domains,2,ms,touches,jobs,peak,flags,busy,want);
        for(unsigned d=0;d<2;d++){
            const auto &map=domains[d];
            // OPP zero releases our floor. Never lower firmware's original
            // vote or bypass the live PERF_LIMITS_GET bounds in update().
            khz[d]=!asleep && want[d] && want[d]<map.opp_count?map.opp_perf[want[d]]:0u;
        }
    }
};
}
