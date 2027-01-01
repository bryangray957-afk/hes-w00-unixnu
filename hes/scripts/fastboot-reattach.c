// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host only. Re-enumerate the specific stalled bootloader selected by
// hes_daily_boot.py. Do not seize the interface or reset the parent hub.
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/usb/IOUSBLib.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>

static uint64_t number(const char *s) {
    char *end = NULL;
    if (!s || *s < '0' || *s > '9') return 0;
    errno = 0;
    unsigned long long n = strtoull(s, &end, 10);
    return errno || *end ? 0 : n;
}

int main(int argc, char **argv) {
    if (argc != 3) return 1;
    uint64_t entry = number(argv[1]), location = number(argv[2]);
    if (!entry || !location || location > UINT32_MAX) return 1;
    io_service_t service = IOServiceGetMatchingService(
        kIOMainPortDefault, IORegistryEntryIDMatching(entry));
    if (!service) return 2;
    IOCFPlugInInterface **plugin = NULL;
    SInt32 score = 0;
    IOReturn rc = IOCreatePlugInInterfaceForService(service, kIOUSBDeviceUserClientTypeID,
        kIOCFPlugInInterfaceID, &plugin, &score);
    IOObjectRelease(service);
    if (rc || !plugin) return 3;
    IOUSBDeviceInterface500 **device = NULL;
    HRESULT hr = (*plugin)->QueryInterface(plugin,
        CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID500), (LPVOID *)&device);
    (*plugin)->Release(plugin);
    if (hr || !device) return 4;
    UInt32 port = 0;
    UInt16 vid = 0, pid = 0;
    if ((*device)->GetLocationID(device, &port) || location != port ||
        (*device)->GetDeviceVendor(device, &vid) || vid != 0x18d1 ||
        (*device)->GetDeviceProduct(device, &pid) || pid != 0xd00d) {
        (*device)->Release(device);
        return 5;
    }
    rc = (*device)->USBDeviceOpen(device);
    if (!rc) {
        rc = (*device)->USBDeviceReEnumerate(device, 0);
        if (rc) (*device)->USBDeviceClose(device);
    }
    (*device)->Release(device);
    if (rc) fprintf(stderr, "Re-enumeration failed 0x%x\n", rc);
    return rc ? 6 : 0;
}
