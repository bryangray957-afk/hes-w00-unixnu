// SPDX-License-Identifier: BSD-2-Clause-Patent
// Read-only HID accelerometer diagnostic CLI for HES-W00 BMI3x0.
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/hid/IOHIDDevice.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned g_samples = 0;

static const char *orientation_hint(int32_t ax, int32_t ay, int32_t az) {
    int32_t mx = ax < 0 ? -ax : ax;
    int32_t my = ay < 0 ? -ay : ay;
    int32_t mz = az < 0 ? -az : az;
    if (mz >= mx && mz >= my) return az >= 0 ? "+Z (flat)" : "-Z (face-down)";
    if (mx >= my) return ax >= 0 ? "+X" : "-X";
    return ay >= 0 ? "+Y" : "-Y";
}

static void on_report(void *ctx, IOReturn result, void *sender,
                      IOHIDReportType type, uint32_t report_id,
                      uint8_t *report, CFIndex length) {
    (void)ctx;
    (void)sender;
    (void)type;
    (void)report_id;
    if (result != kIOReturnSuccess || !report || length != 12) return;
    int32_t xyz[3] = {0, 0, 0};
    memcpy(xyz, report, sizeof(xyz));
    ++g_samples;
    printf("sample %u: ax=%d ay=%d az=%d (milli-g)  dominant=%s\n",
           g_samples, xyz[0], xyz[1], xyz[2], orientation_hint(xyz[0], xyz[1], xyz[2]));
    fflush(stdout);
}

static bool prop_matches_int(CFDictionaryRef props, CFStringRef key, int64_t want) {
    CFTypeRef v = CFDictionaryGetValue(props, key);
    if (!v || CFGetTypeID(v) != CFNumberGetTypeID()) return false;
    int64_t got = 0;
    return CFNumberGetValue((CFNumberRef)v, kCFNumberSInt64Type, &got) && got == want;
}

static bool prop_matches_str(CFDictionaryRef props, CFStringRef key, CFStringRef want) {
    CFTypeRef v = CFDictionaryGetValue(props, key);
    if (!v || CFGetTypeID(v) != CFStringGetTypeID()) return false;
    return CFStringCompare((CFStringRef)v, want, 0) == kCFCompareEqualTo;
}

static io_service_t find_accel(void) {
    CFMutableDictionaryRef match = IOServiceMatching("HesMotionHID");
    if (!match) return IO_OBJECT_NULL;
    io_iterator_t it = IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, match, &it) != KERN_SUCCESS) {
        return IO_OBJECT_NULL;
    }
    io_service_t found = IO_OBJECT_NULL;
    io_service_t s = IO_OBJECT_NULL;
    while (!found && (s = IOIteratorNext(it))) {
        CFMutableDictionaryRef props = NULL;
        if (IORegistryEntryCreateCFProperties(s, &props, kCFAllocatorDefault, 0) == KERN_SUCCESS && props) {
            if (prop_matches_str(props, CFSTR("Product"), CFSTR("HES BMI3x0 Accelerometer")) &&
                prop_matches_int(props, CFSTR("PrimaryUsagePage"), 0x20) &&
                prop_matches_int(props, CFSTR("PrimaryUsage"), 0x73) &&
                prop_matches_int(props, CFSTR("LocationID"), 0x48455330)) {
                found = s;
                s = IO_OBJECT_NULL;
            }
            CFRelease(props);
        }
        if (s) IOObjectRelease(s);
    }
    IOObjectRelease(it);
    return found;
}

int main(int argc, const char **argv) {
    int seconds = 8;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--seconds") == 0 && i + 1 < argc) {
            char *end = NULL;
            long v = strtol(argv[++i], &end, 10);
            if (!end || *end != '\0' || v < 1 || v > 60) {
                fprintf(stderr, "hes-sensor-probe: --seconds must be 1..60\n");
                return 2;
            }
            seconds = (int)v;
        } else {
            fprintf(stderr, "usage: hes-sensor-probe [--seconds 1..60]\n");
            return 2;
        }
    }

    io_service_t svc = find_accel();
    if (!svc) {
        fprintf(stderr, "hes-sensor-probe: HES BMI3x0 Accelerometer (HesMotionHID) not found in IORegistry\n");
        return 1;
    }
    IOHIDDeviceRef hid = IOHIDDeviceCreate(kCFAllocatorDefault, svc);
    IOObjectRelease(svc);
    if (!hid) {
        fprintf(stderr, "hes-sensor-probe: IOHIDDeviceCreate failed\n");
        return 1;
    }
    IOReturn rc = IOHIDDeviceOpen(hid, kIOHIDOptionsTypeNone);
    if (rc != kIOReturnSuccess) {
        fprintf(stderr, "hes-sensor-probe: IOHIDDeviceOpen failed (0x%08x)\n", (unsigned)rc);
        CFRelease(hid);
        return 1;
    }

    uint8_t report_buf[32] = {0};
    IOHIDDeviceRegisterInputReportCallback(hid, report_buf, sizeof(report_buf), on_report, NULL);
    IOHIDDeviceScheduleWithRunLoop(hid, CFRunLoopGetCurrent(), kCFRunLoopDefaultMode);

    uint32_t interval_us = 100000u; /* 10 Hz */
    rc = IOHIDDeviceSetReport(hid, kIOHIDReportTypeFeature, 0,
                              (const uint8_t *)&interval_us, sizeof(interval_us));
    if (rc != kIOReturnSuccess) {
        fprintf(stderr, "hes-sensor-probe: failed to set report interval (0x%08x)\n", (unsigned)rc);
        IOHIDDeviceUnscheduleFromRunLoop(hid, CFRunLoopGetCurrent(), kCFRunLoopDefaultMode);
        IOHIDDeviceClose(hid, kIOHIDOptionsTypeNone);
        CFRelease(hid);
        return 1;
    }

    printf("hes-sensor-probe: streaming BMI3x0 accel at 10 Hz for %d s...\n", seconds);
    fflush(stdout);
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, (CFTimeInterval)seconds, false);

    uint32_t stop_us = 0u;
    (void)IOHIDDeviceSetReport(hid, kIOHIDReportTypeFeature, 0,
                               (const uint8_t *)&stop_us, sizeof(stop_us));
    IOHIDDeviceUnscheduleFromRunLoop(hid, CFRunLoopGetCurrent(), kCFRunLoopDefaultMode);
    IOHIDDeviceClose(hid, kIOHIDOptionsTypeNone);
    CFRelease(hid);

    printf("hes-sensor-probe: done, received %u samples\n", g_samples);
    return g_samples > 0 ? 0 : 1;
}
