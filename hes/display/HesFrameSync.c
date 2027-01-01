/* HES-W00 only. Keep XNU's complete clean + invalidate to PoC. The source
 * belongs to a single live, virtually contiguous read-only IOMemoryMap.
 * No assumptions about physical contiguity or the GPU's cache coherency. */
#include <mach/vm_types.h>
#include <kern/clock.h>
#include <kern/machine.h>
#include <arm/caches_internal.h>
#include <arm/cpu_data.h>
#include <arm/cpu_data_internal.h>
#include <arm/cpu_internal.h>
#include <kern/thread.h>

#if defined(__ARM_COHERENT_IO__) || !defined(__arm64__)
#error "HES region sync requires the noncoherent arm64 cache implementation"
#endif

int hes_sync_fp16(uintptr_t address, size_t bytes);

#ifdef HES_SYNC_PAIR
#include <kern/thread_call.h>
#include <kern/misc_protos.h>
#include <mach/mach_time.h>
#include "HesSyncPair.h"
extern uint64_t hes_sync_pair_sample;
extern unsigned hes_panel_dark;
extern void hes_record(const char *);

static void
hes_sync_assist(thread_call_param_t arg, thread_call_param_t unused)
{
    (void)unused;
    struct hes_sync_job *job = arg;
    cpu_data_t *cpu = getCpuDatap();
    if (cpu && !cpu->cpu_cache_dispatch) {
        unsigned done = hes_sync_drain(job);
        __atomic_fetch_add(&job->assisted, done, __ATOMIC_RELEASE);
    }
}

static inline uint64_t
hes_sync_us(uint64_t ticks)
{
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(ticks, &ns);
    return ns / 1000u;
}

/* The worker has no display, memory-descriptor, or GPU lock dependencies.
 * Its only input is a live, validated mapping and its last operation on
 * each range is XNU's DSB SY. Cancel and join before the conversion or
 * ANY release of this mapping. No fire-and-forget callback can outlive it. */
static __attribute__((noinline)) int
hes_sync_pair(uintptr_t address)
{
    static struct hes_sync_job job;
    static struct hes_sync_trial trial;
    static thread_call_t calls[HES_SYNC_HELPERS];
    static unsigned in_use, runs;
    const uint64_t sample = __atomic_load_n(&hes_sync_pair_sample, __ATOMIC_ACQUIRE);
    if (!sample || __atomic_load_n(&hes_panel_dark, __ATOMIC_ACQUIRE) ||
        !ml_get_interrupts_enabled() || get_preemption_level() ||
        hes_sync_us(mach_absolute_time() - sample) > 120000u ||
        __atomic_exchange_n(&in_use, 1u, __ATOMIC_ACQUIRE)) return 0;

    int handled = 0;
    int mode = hes_sync_select(&trial, hes_sync_us(mach_absolute_time()));
    if (mode >= 0) {
        for (unsigned i = 0; i < HES_SYNC_HELPERS; ++i) {
            if (!calls[i]) calls[i] = thread_call_allocate_with_options(hes_sync_assist, &job,
                THREAD_CALL_PRIORITY_KERNEL, THREAD_CALL_OPTIONS_ONCE);
        }
        unsigned base = trial.baseline;
        uint64_t start = mach_absolute_time();
        __atomic_store_n(&job.next, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&job.assisted, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&job.base, address, __ATOMIC_RELEASE);
        if (mode) for (unsigned i = 0; i < HES_SYNC_HELPERS; ++i)
            if (calls[i]) thread_call_enter(calls[i]);
        unsigned local = hes_sync_drain(&job);
        if (mode) for (unsigned i = 0; i < HES_SYNC_HELPERS; ++i)
            if (calls[i]) thread_call_cancel_wait(calls[i]);
        unsigned other = __atomic_load_n(&job.assisted, __ATOMIC_ACQUIRE);
        __atomic_store_n(&job.base, (uintptr_t)0, __ATOMIC_RELEASE);
        uint64_t took = hes_sync_us(mach_absolute_time() - start);
        handled = (local + other == HES_SYNC_N);
        hes_sync_result(&trial, handled && took < 25000u ? (unsigned)took : 0, other);
        if (mode && (++runs <= 4 || !(runs & 127u))) {
            char line[88];
            snprintf(line, sizeof(line), HES_SYNC_MARK "%x %x %x %x %x %x",
                     runs, base, (unsigned)took, other, trial.left, (unsigned)handled);
            hes_record(line);
        }
    }
    __atomic_store_n(&in_use, 0u, __ATOMIC_RELEASE);
    return handled;
}
#ifdef HES_BALDUR_SYNC
/* A cool sample only authorizes additional workers. Use the same R159
 * loop on the caller when the helpers are ineligible, busy or backed off.
 * A private cursor cannot race the shared job, even on a nested call. */
static __attribute__((noinline)) int
hes_sync_serial(uintptr_t address)
{
    struct hes_sync_job serial = {address, 0, 0};
    return hes_sync_drain(&serial) == HES_SYNC_N;
}
#endif
#endif

int
hes_sync_fp16(uintptr_t address, size_t bytes)
{
    if (bytes != 1440u * 2304u * 8u || !address || (address & 4095u) ||
        address > UINTPTR_MAX - bytes || PAGE_SIZE != 4096u) {
        return 0;
    }

    /* flush_dcache's per-page physical addresses are only used for the
     * platform callback. Keep that path intact when a callback exists. */
    cpu_data_t *cpu = getCpuDatap();
    if (!cpu || cpu->cpu_cache_dispatch != NULL) {
        return 0;
    }
#ifdef HES_BALDUR_DVFS
    if (ml_get_interrupts_enabled() && !get_preemption_level()) hes_fp16_begin();
#endif
#ifdef HES_SYNC_PAIR
    if (hes_sync_pair(address)) return 1;
#endif
#ifdef HES_BALDUR_SYNC
    return hes_sync_serial(address);
#else
    const size_t chunk = 256u * 1024u;
    while (bytes) {
        size_t n = bytes < chunk ? bytes : chunk;
        FlushPoC_DcacheRegion(address, n);
        address += n;
        bytes -= n;
    }
    return 1;
#endif
}
