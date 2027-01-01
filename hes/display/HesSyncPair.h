/* Full 1440x2304 FP16 map, with a short final chunk. The calling thread
 * always drains the queue itself, even if the helper never starts. */
#ifndef HES_SYNC_PAIR_H
#define HES_SYNC_PAIR_H
#define HES_SYNC_BYTES (1440u*2304u*8u)
#ifdef HES_BALDUR_SYNC
/* R159 uses four 64-byte-aligned slices above 4 MiB. This mapping is
 * exactly divisible, so no two workers can touch the same cache line. */
#define HES_SYNC_UNIT (HES_SYNC_BYTES/4u)
#define HES_SYNC_HELPERS 3u
#define HES_SYNC_MARK "MARK DPU SYNC4 "
#ifdef HES_BALDUR_DVFS
extern void hes_fp16_begin(void);
#endif
_Static_assert(HES_SYNC_BYTES >= (4u<<20) && !(HES_SYNC_BYTES%256u), "R159 slices");
#else
#define HES_SYNC_UNIT (256u*1024u)
#define HES_SYNC_HELPERS 1u
#define HES_SYNC_MARK "MARK DPU SYNC2 "
#endif
#define HES_SYNC_N ((HES_SYNC_BYTES+HES_SYNC_UNIT-1u)/HES_SYNC_UNIT)

struct hes_sync_job {
    uintptr_t base;
    unsigned next, assisted;
};

#ifdef HES_BALDUR_SYNC
static __attribute__((noinline)) unsigned
#else
static inline unsigned
#endif
hes_sync_drain(struct hes_sync_job *job)
{
    uintptr_t base = __atomic_load_n(&job->base, __ATOMIC_ACQUIRE);
    unsigned done = 0;
    for (;;) {
        unsigned i = __atomic_fetch_add(&job->next, 1u, __ATOMIC_RELAXED);
        if (i >= HES_SYNC_N) break;
        unsigned offset = i * HES_SYNC_UNIT;
        unsigned bytes = HES_SYNC_BYTES - offset;
        unsigned span = bytes < HES_SYNC_UNIT ? bytes : HES_SYNC_UNIT;
#ifdef HES_BALDUR_SYNC
        nm_v2_arm64_civac_span(base + offset, base + offset + span);
#else
        FlushPoC_DcacheRegion(base + offset, span);
#endif
        ++done;
    }
    return done;
}

struct hes_sync_trial {
    uint64_t last, retry;
    unsigned baseline, serial, probes, total, left;
};

/* Compare the first two assisted frames against two recent single-core
 * frames from the same burst. Retest every 32 assisted frames. Back off
 * on a missed dispatch, a long tail, or less than 10% savings. */
static inline int
hes_sync_select(struct hes_sync_trial *t, uint64_t us)
{
    if (us < t->retry) return -1;
    if (!t->last || us < t->last || us - t->last > 100000u) {
        t->serial = t->baseline = t->probes = t->total = t->left = 0;
    }
    t->last = us;
    return t->serial == 2;
}

static inline void
hes_sync_result(struct hes_sync_trial *t, unsigned us, unsigned assisted)
{
    int ok = us > 0 && us < 25000u;
    if (t->serial != 2) {
        if (ok && us >= 4000u) {
            t->baseline += us;
            ++t->serial;
            return;
        }
    } else if (ok && assisted && 2u*us < t->baseline + t->baseline/2u) {
        if (t->left) {
            if (!--t->left) t->last = 0;
            return;
        }
        t->total += us;
        if (++t->probes < 2) return;
        if (10u*t->total <= 9u*t->baseline) {
            t->left = 30;
            return;
        }
    }
    t->retry = t->last + 1000000u;
    t->last = 0;
}
#endif
