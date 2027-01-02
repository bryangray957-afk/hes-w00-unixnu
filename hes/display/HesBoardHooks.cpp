// HES has no Sheng standby service, GPU scheduler or DPU interrupt provider.
// The static kernel link requires definitions for Darwin weak imports.
#include <IOKit/IOLib.h>
#include <libkern/libkern.h>
#include <kern/clock.h>
#ifdef HES_GOODIX
#include "../package/HesTouchBoard.h"
#endif
extern "C" {
volatile uint32_t sheng_system_sleeping = 0;
#ifdef HES_SMP_EDGE_STUB
extern uint64_t hes_edge_input_until;
extern unsigned hes_edge_input_seen;
uint64_t hes_edge_input_until = 0;
unsigned hes_edge_input_seen = 0;
#endif
bool sheng_sched_has_active_gpu_render() { return false; }
void sheng_gpu_note_display_wait() {}
void sheng_display_standby_notify(bool) {}
void sheng_display_standby_wait_awake() {}
int sheng_dpu_vblank_register(void (*)(void *), void *) { return -1; } // use timer
void sheng_dpu_vblank_arm(bool) {}
uint64_t sheng_dpu_vblank_last_abs() { return 0; }

// A negative override preserves the upstream macOS policy.
int native_aks_per_user_not_found() { return -1; }
int native_aks_soft_screen_lock() { return -1; }
void hes_record(const char *);
volatile unsigned hes_gpu_clients,hes_gpu_busy_pct;
// Device-side timestamps survive USB polling delays and dropped text events.
uint64_t hes_first_event[5];
// FF: bracket one paired XNU calendar/absolute sample with raw counter reads.
// Drop a preempted sample. Only the low 32 bits of each ms clock go on USB.
bool hes_clock_sample(unsigned *out){
    uint64_t hz,before,after,absolute,ns;
    clock_sec_t sec;
    clock_usec_t us;
    __asm__ volatile("mrs %0, cntfrq_el0\n\tisb\n\tmrs %1, cntvct_el0"
                     : "=r"(hz),"=r"(before) :: "memory");
    clock_get_calendar_absolute_and_microtime(&sec,&us,&absolute);
    __asm__ volatile("isb\n\tmrs %0, cntvct_el0" : "=r"(after) :: "memory");
    if(!hz || after<before || after-before>hz/1000)return false;
    const uint64_t raw=before+(after-before)/2;
    absolutetime_to_nanoseconds(absolute,&ns);
    out[0]=unsigned(hz);
    out[1]=unsigned(raw>>32);out[2]=unsigned(raw);
    out[3]=unsigned(absolute>>32);out[4]=unsigned(absolute);
    out[5]=unsigned(ns/1000000);
    out[6]=unsigned(sec)*1000u+us/1000u;
    return true;
}
void hes_touch_boot();
void hes_first_mark(unsigned slot){
    if(slot>=5 || __atomic_load_n(&hes_first_event[slot],__ATOMIC_RELAXED))return;
#ifdef HES_GOODIX
    if(slot==3)hes_touch_boot();
#endif
    uint64_t now,empty=0;
    __asm__ volatile("mrs %0, cntvct_el0":"=r"(now));
    __atomic_compare_exchange_n(&hes_first_event[slot],&empty,now,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED);
}
volatile unsigned hes_ws_submit_ok,hes_ws_submit_fail;
unsigned hes_ws_activity[7];
unsigned hes_present_counts[7];
unsigned hes_diag_contacts,hes_diag_touch[5];
#ifdef HES_GOODIX
extern unsigned hes_gui_events;
unsigned hes_touch_desktop_submit;
#endif
#ifdef HES_INTERACTIVE_CPU
void hes_ws_cpu_hint();
#endif
void hes_ws_submit_observed(unsigned status){
#ifdef HES_INTERACTIVE_CPU
    if(!status)hes_ws_cpu_hint();
#endif
#ifdef __arm64__
    hes_first_mark(status?2:1);
#endif
#ifdef HES_GOODIX
    // Record the qualifying submit here, not at the next 100 ms worker tick.
    if(!status && !__atomic_load_n(&hes_touch_desktop_submit,__ATOMIC_RELAXED) &&
       hes::TouchStart::desktopReady(__atomic_load_n(&hes_gui_events,__ATOMIC_ACQUIRE)))
        __atomic_store_n(&hes_touch_desktop_submit,1u,__ATOMIC_RELEASE);
#endif
    volatile unsigned *counter=status?&hes_ws_submit_fail:&hes_ws_submit_ok;
    if(__atomic_fetch_add(counter,1u,__ATOMIC_RELAXED))return;
    char line[64];
    snprintf(line,sizeof(line),"MARK WS submit rc=%x",status);
    hes_record(line);
}
#ifdef HES_ICELAND_DVFS
void hes_client_cpu_hint();
#endif
void sheng_sched_note_gpu_client_thread(){
#ifdef HES_ICELAND_DVFS
    hes_client_cpu_hint();
#endif
    if(!__atomic_fetch_add(&hes_gpu_clients,1u,__ATOMIC_RELAXED))hes_record("GPU first client submission");
}
#ifdef HES_INTERACTIVE_CPU
void hes_cpu_hint(bool,unsigned);
#endif
void hes_gpu_activity_notify(uint32_t pct){
#ifdef HES_INTERACTIVE_CPU
    if(pct>=25 && pct<=100)hes_cpu_hint(false,pct);
#endif
    __atomic_store_n(&hes_gpu_busy_pct,pct>100?100:pct,__ATOMIC_RELAXED);
}
void native_aks_call_detail(uint32_t selector, uint32_t count, uint64_t, int32_t result) {
    static unsigned failures;
    if (!result || __atomic_fetch_add(&failures, 1u, __ATOMIC_RELAXED) >= 32) return;
    char line[96];
    snprintf(line, sizeof(line), "AKS selector=%u inputs=%u error=%x", selector, count, (unsigned)result);
    hes_record(line);
}
}
