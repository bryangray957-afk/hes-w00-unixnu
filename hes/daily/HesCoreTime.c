// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from UniXNU-baldur R175s4, BaldurPlatformIpc/BaldurSleep.cpp.
// Continuous clock ABI and a volatile boot calendar. No GPIO or RTC writes.
#ifndef HES_CORETIME_TEST
#include <sys/param.h>
#include <sys/errno.h>
#include <sys/sysctl.h>
#include <kern/clock.h>
#include <mach/mach_time.h>
#include <machine/machine_routines.h>
#include <IOKit/IOBSD.h>
extern uint64_t ml_get_hwclock(void);
#endif

// mach_absolute_time() can include a per-core correction. Latch both
// readings on the same core. No conversion or user copy with IRQs masked.
static uint64_t hes_continuous_us(uint64_t *absolute) {
    boolean_t irq = ml_set_interrupts_enabled(FALSE);
    if (absolute) *absolute = mach_absolute_time();
    uint64_t ticks = ml_get_hwclock();
    ml_set_interrupts_enabled(irq);
    uint64_t ns;
    absolutetime_to_nanoseconds(ticks, &ns);
    return ns / 1000;
}

#ifdef HES_DAILY_BUILD_UTC
// The packaging time remains the fallback. Never write an OS correction
// to the hardware, SMEM or SDAM. A board offset is considered only once
// at calendar initialisation. Subsequent reads use the continuous clock.
extern void armdt_platform_clock_register(int (*read)(uint64_t *),void (*set)(uint64_t));
static uint64_t hes_calendar_base=HES_DAILY_BUILD_UTC;
#ifdef HES_STOCK_RTC
extern unsigned hes_board_rtc(uint64_t floor,uint64_t *seconds);
static unsigned hes_tried,hes_rtc_result;
static uint64_t hes_rtc_base;
unsigned hes_rtc_status(void);
unsigned hes_rtc_status(void) {
    return __atomic_load_n(&hes_rtc_result,__ATOMIC_ACQUIRE);
}
// Only synchronise the gauge if an independent, bounded RTC measurement
// agrees with the OS calendar. A build timestamp or sysctl offset is
// insufficient. Never substitute one of those on read failure.
uint64_t hes_rtc_gauge_utc(void);
uint64_t hes_rtc_gauge_utc(void) {
    if (hes_rtc_status()!=1) return 0;
    const uint64_t projected=hes_rtc_base+hes_continuous_us(NULL)/1000000;
    clock_sec_t sec=0;
    clock_usec_t us=0;
    clock_get_calendar_microtime(&sec,&us);
    return sec<0x967a0580ULL && sec+2>=projected && sec<=projected+2?sec:0;
}
#endif
static int hes_calendar_read(uint64_t *seconds) {
#ifdef HES_STOCK_RTC
    if (!__atomic_exchange_n(&hes_tried,1u,__ATOMIC_ACQ_REL)) {
        uint64_t now=0;
        unsigned reason=hes_board_rtc(HES_DAILY_BUILD_UTC,&now);
        if (reason==1) {
            uint64_t elapsed=hes_continuous_us(NULL)/1000000;
            if (now>=HES_DAILY_BUILD_UTC+elapsed) {
                uint64_t expected=HES_DAILY_BUILD_UTC;
                hes_rtc_base=now-elapsed;
                (void)__atomic_compare_exchange_n(&hes_calendar_base,&expected,hes_rtc_base,
                    false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
            } else reason=12;
        }
        __atomic_store_n(&hes_rtc_result,reason,__ATOMIC_RELEASE);
    }
#endif
    const uint64_t elapsed=hes_continuous_us(NULL)/1000000;
    *seconds=__atomic_load_n(&hes_calendar_base,__ATOMIC_ACQUIRE)+elapsed;
    return 0;
}
static void hes_calendar_set(uint64_t seconds) {
    const uint64_t elapsed=hes_continuous_us(NULL)/1000000;
    if (seconds>=elapsed) {
#ifdef HES_STOCK_RTC
        __atomic_store_n(&hes_tried,1u,__ATOMIC_RELEASE);
#endif
        __atomic_store_n(&hes_calendar_base,seconds-elapsed,__ATOMIC_RELEASE);
    }
}
// ArmDTPlatform queries the clock before the normal board probes run.
__attribute__((constructor)) static void hes_calendar_register(void) {
    armdt_platform_clock_register(hes_calendar_read,hes_calendar_set);
}
#endif

static int hes_monotonic_read SYSCTL_HANDLER_ARGS {
    (void)oidp; (void)arg1;
    if (!arg2) {
        uint32_t seconds = (uint32_t)(hes_continuous_us(NULL) / 1000000);
        return SYSCTL_OUT(req, &seconds, sizeof(seconds));
    }
    // CoreTime reads a scalar. XNU clock_initialize_calendar and
    // clock_wakeup_calendar_legacy request two 64-bit values.
    struct { uint64_t us, absolute; } sample;
    size_t n = req->oldptr && req->oldlen > sizeof(sample.us) ? sizeof(sample) : sizeof(sample.us);
    if (req->oldptr && req->oldlen < n) return ENOMEM;
    sample.us = hes_continuous_us(&sample.absolute);
    return SYSCTL_OUT(req, &sample, n);
}

static int hes_clock_offset SYSCTL_HANDLER_ARGS {
    (void)oidp; (void)arg1; (void)arg2;
    if (req->newptr && !IOCurrentTaskHasEntitlement("com.apple.private.settime")) return EPERM;
    static int64_t correction = INT64_MIN;
    int64_t value = __atomic_load_n(&correction, __ATOMIC_ACQUIRE);
    if (value == INT64_MIN) {
        clock_sec_t sec;
        clock_usec_t usec;
        clock_get_calendar_microtime(&sec, &usec);
        value = (int64_t)sec * 1000000 + usec - (int64_t)hes_continuous_us(NULL);
    }
    if (req->oldptr || !req->newptr) {
        int err = SYSCTL_OUT(req, &value, sizeof(value));
        if (err || !req->newptr) return err;
    }
    if (req->newlen != sizeof(value)) return EINVAL;
    int err = SYSCTL_IN(req, &value, sizeof(value));
    if (!err) __atomic_store_n(&correction, value, __ATOMIC_RELEASE);
    return err;
}

#ifndef HES_CORETIME_TEST
static int64_t hes_clock_resolution = 1;
SYSCTL_PROC(_kern, OID_AUTO, monotonicclock, CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_KERN | CTLFLAG_LOCKED,
    NULL, 0, hes_monotonic_read, "IU", "Continuous seconds");
SYSCTL_PROC(_kern, OID_AUTO, monotonicclock_usecs, CTLTYPE_QUAD | CTLFLAG_RD | CTLFLAG_KERN | CTLFLAG_LOCKED,
    NULL, 1, hes_monotonic_read, "Q", "Continuous microseconds and optional paired absolute time");
SYSCTL_QUAD(_kern, OID_AUTO, monotonicclock_rate_usecs, CTLFLAG_RD | CTLFLAG_KERN | CTLFLAG_LOCKED,
    &hes_clock_resolution, "Microsecond resolution");
// CoreTime spells this key with a single c in monotoniclock.
SYSCTL_PROC(_kern, OID_AUTO, monotoniclock_offset_usecs, CTLTYPE_QUAD | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    NULL, 0, hes_clock_offset, "Q", "In-memory UTC offset since power-on");
#endif
