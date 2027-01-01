// SPDX-License-Identifier: MIT
#pragma once
#include <atomic>
#include <stdint.h>
#include <time.h>

// Hardware display updates on WindowServer's main thread only. Nested
// Metal scopes charge exclusive wall time. The thread clock is read only
// twice per update, never at a draw, and overlaps the wall-time buckets.
struct HesCaCost {
    enum Bucket : unsigned { Resource, Import, Pipeline, Encode, Submit, Wait, Reset, Other };
    uint64_t ns[Other]{}, cpuAtStart=0, last=0, bytes=0;
    unsigned bucket=Other, resets=0, calls=0;
    void start(uint64_t cpu){
        *this=HesCaCost{};
        cpuAtStart=cpu;
    }
    void enter(unsigned b,uint64_t t){
        if(bucket<Other && t>=last)ns[bucket]+=t-last;
        bucket=b;
        last=t;
    }
    void saved(uint64_t n){
        bytes+=n;
        if(resets<31)++resets;
    }
};
static thread_local HesCaCost *hesCa=nullptr;
struct HesCaScope {
    HesCaCost *track=nullptr;
    unsigned parent=HesCaCost::Other;
    explicit HesCaScope(unsigned next) noexcept {
        if(hesCa && hesCa->bucket!=next){
            track=hesCa;
            parent=track->bucket;
            track->enter(next,clock_gettime_nsec_np(CLOCK_UPTIME_RAW));
        }
    }
    ~HesCaScope() noexcept {
        if(track && track==hesCa)track->enter(parent,clock_gettime_nsec_np(CLOCK_UPTIME_RAW));
    }
};

// The render thread never waits on a reader. Only the utility block
// transfers the snapshot to the driver. Newer long updates can preempt
// a throttled gap-only sample. No texture or process address leaves here.
struct HesCaReport {
    struct Sample {
        uint64_t end;
        uint16_t words[16];
    };
    std::atomic_flag gate=ATOMIC_FLAG_INIT;
    std::atomic<bool> pending{false};
    Sample data{};
    uint64_t previous=0, reported=0;
    unsigned priority=0;
    static uint16_t duration(uint64_t ns){
        const auto q=ns/250000;
        return uint16_t(q<511?q:511);
    }
    void finish(uint64_t begin,uint64_t drain,uint64_t posted,uint64_t end,
                uint64_t cpu,const HesCaCost &cost){
        if(!begin || drain<begin || posted<drain || end<posted || begin<previous){
            previous=0;
            return;
        }
        const uint64_t gap=previous?begin-previous:0;
        previous=end;
        const uint64_t span=end-begin;
        const unsigned rank=span>=30000000 ? 3 : span>=16000000 ? 2 :
                            span>=10000000 ? 1 : gap>=18000000 && gap<=100000000 ? 1 : 0;
        if(!rank || (reported && end>=reported && rank<=priority &&
                     end-reported<(rank>=2?24000000u:80000000u)))return;
        if(gate.test_and_set(std::memory_order_acquire))return;
        const uint64_t tick=end/125000;
        auto &v=data.words;
        data.end=end;
        v[0]=duration(end-posted); v[1]=duration(posted-drain);
        v[2]=duration(drain-begin); v[3]=duration(gap);
        v[4]=tick&511; v[5]=(tick>>9)&511;
        v[6]=cost.cpuAtStart && cpu>=cost.cpuAtStart ? duration(cpu-cost.cpuAtStart) : 511;
        for(unsigned i=0;i<HesCaCost::Other;i++)v[7+i]=duration(cost.ns[i]);
        const auto chunks=cost.bytes>>19;
        v[14]=uint16_t(chunks<511?chunks:511);
        v[15]=uint16_t((cost.calls&480)|(cost.resets&31));
        priority=rank;
        reported=end;
        pending.store(true,std::memory_order_release);
        gate.clear(std::memory_order_release);
    }
    Sample take(){
        if(!pending.load(std::memory_order_acquire) ||
           gate.test_and_set(std::memory_order_acquire))return {};
        Sample result=data;
        data.end=0;
        pending.store(false,std::memory_order_relaxed);
        gate.clear(std::memory_order_release);
        return result;
    }
    static bool fresh(const Sample &sample,uint64_t now){
        return sample.end && now>=sample.end && now-sample.end<2000000000;
    }
};
