// SPDX-License-Identifier: MIT
#pragma once
#include <atomic>
#include <stdint.h>

// One writer (the hardware display update on the WindowServer main thread).
// Publish only a slow update. The next submit may hand it to the statistics
// worker. Neither a missing sample nor a busy worker delays an update.
struct HesUpdateTime {
    std::atomic<uint64_t> pending{0};
    uint64_t previous=0,reported=0;
    static constexpr uint64_t slot=125000,mask=(1u<<18)-1;
    static uint64_t duration(uint64_t ns){
        const auto q=ns/250000;
        return q<511?q:511;
    }
    void finish(uint64_t begin,uint64_t drain,uint64_t submit,uint64_t end){
        if(!begin || drain<begin || submit<drain || end<submit || begin<previous){
            previous=0;
            return;
        }
        const uint64_t gap=previous?begin-previous:0;
        previous=end;
        // Avoid sampling a wake after idle as a compositor stall. Keep
        // sustained traffic bounded even if every animation frame is late.
        if(end-begin<10000000 && (gap<12000000 || gap>100000000))return;
        if(reported && end>=reported && end-reported<50000000)return;
        reported=end;
        pending.store(((end/slot)<<36) | (duration(gap)<<27) |
                      (duration(drain-begin)<<18) | (duration(submit-drain)<<9) |
                      duration(end-submit),std::memory_order_release);
    }
    static bool fresh(uint64_t sample,uint64_t now){
        return sample && (((now/slot)-(sample>>36))&0xfffffff)<16000;
    }
};
