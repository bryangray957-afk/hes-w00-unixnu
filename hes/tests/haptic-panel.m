// Run the real selection and click logic with no device or registry access.
#import <Foundation/Foundation.h>
#import <IOKit/hid/IOHIDDevice.h>
#import <IOKit/IOKitLib.h>
#include <assert.h>
#include <stdio.h>
#include "HesRgbMessages.h"
static NSDictionary *listing[3];
static unsigned count,position,opened,closed,issued,chosen,freed,failed;
static BOOL torn;
static CFMutableDictionaryRef matchClass(const char *name){
    assert(!strcmp(name,"HesHapticHID"));
    return CFDictionaryCreateMutable(NULL,0,NULL,NULL);
}
static IOReturn services(mach_port_t port,CFDictionaryRef match,io_iterator_t *it){
    assert(port==kIOMainPortDefault && match);
    CFRelease(match);position=0;freed=0;
    *it=100;return 0;
}
static io_service_t next(io_iterator_t it){assert(it==100);return position<count?++position:0;}
static BOOL valid(io_iterator_t it){assert(it==100);return !torn;}
static IOReturn get(io_service_t unit,CFMutableDictionaryRef *props,CFAllocatorRef alloc,IOOptionBits opts){
    assert(alloc==kCFAllocatorDefault && unit && unit<=count && !opts);
    *props=(__bridge_retained CFMutableDictionaryRef)[listing[unit-1] mutableCopy];
    return 0;
}
static void releaseObj(io_object_t ref){
    assert(ref && (ref<=count || ref==100));
    ++freed;
}
static IOHIDDeviceRef create(CFAllocatorRef alloc,io_service_t unit){
    assert(alloc==kCFAllocatorDefault);
    chosen=unit;
    return (IOHIDDeviceRef)CFRetain(CFSTR("HES test target"));
}
static IOReturn openOne(IOHIDDeviceRef d,IOOptionBits opts){
    assert(d && !opts);++opened;
    return failed==1?kIOReturnNotPrivileged:0;
}
static IOReturn sendOne(IOHIDDeviceRef d,IOHIDReportType type,CFIndex id,const uint8_t *data,CFIndex n){
    assert(d && !id && type==kIOHIDReportTypeOutput && n==2 && data[0]==3 && data[1]==100);
    ++issued;
    return failed==2?kIOReturnBusy:0;
}
static void closeOne(IOHIDDeviceRef d,IOOptionBits opts){
    assert(d && !opts);++closed;
}
#define IOServiceMatching matchClass
#define IOServiceGetMatchingServices services
#define IOIteratorNext next
#define IOIteratorIsValid valid
#define IOObjectRelease releaseObj
#define IORegistryEntryCreateCFProperties get
#define IOHIDDeviceCreate create
#define IOHIDDeviceOpen openOne
#define IOHIDDeviceSetReport sendOne
#define IOHIDDeviceClose closeOne
#import "HesFeedback.h"
int main(void){
    @autoreleasepool{
        assert(hesClickOnce(2)==kIOReturnBadArgument);
        assert(hesClickOnce(0)==kIOReturnNotFound && !opened && freed==1);
        listing[0]=@{@"Product":@"HES Right Haptics",@"LocationID":@0x48455334,@"Built-In":@YES,
                    @"PrimaryUsagePage":@14,@"PrimaryUsage":@1,@"Transport":@"I2C"};
        listing[1]=@{@"Product":@"HES Left Haptics",@"LocationID":@0x48455335,@"Built-In":@YES,
                    @"PrimaryUsagePage":@14,@"PrimaryUsage":@1,@"Transport":@"I2C"};
        count=2;
        for(unsigned k=0;k<2;++k){
            for(NSString *key in listing[k]){
                NSMutableDictionary *bad=[listing[k] mutableCopy];bad[key]=@0;
                assert(!hesActuatorMatches(bad,k));
            }
            assert(!hesClickOnce(k) && chosen==k+1 && freed==3 && opened==k+1 && issued==opened && closed==opened);
        }
        count=3;listing[2]=listing[0];
        assert(hesClickOnce(0)==kIOReturnExclusiveAccess && issued==2 && freed==4);
        torn=YES;
        assert(hesClickOnce(1)==kIOReturnNotReady && issued==2 && freed==4);
        torn=NO;failed=1;
        assert(hesClickOnce(1)==kIOReturnNotPrivileged && opened==3 && issued==2 && closed==2);
        failed=2;
        assert(hesClickOnce(1)==kIOReturnBusy && opened==4 && issued==3 && closed==3);
        puts("HES haptic UI, explicit left/right, duplicate guard, hotplug, access denied and single HID output OK");
        HesRgbInfo r={0};
        assert(__builtin_offsetof(HesRgbInfo,configReads)==92);
        assert([hesFanSpeed(r.fan,NO) containsString:@"等待"]);
        r.fan=(HesFanReadout){7,7000,0,0,0,0,560,-1};
        assert([hesFanSpeed(r.fan,NO) containsString:@"等待反馈"]);
        assert([hesFanHistory(r.fan,NO) containsString:@"尚无有效"]);
        r.fan.rpm=7250;r.fan.bestRpm=7250;
        assert([hesFanSpeed(r.fan,NO) containsString:@"实测 7250"]);
        assert([hesFanSpeed(r.fan,YES) containsString:@"未更新"]);
        assert(![hesFanHistory(r.fan,YES) containsString:@"56.0"]);
        r.fan.target=0;r.fan.rpm=-1;
        assert([hesFanSpeed(r.fan,NO) containsString:@"当前无需启动"]);
        assert([hesFanHistory(r.fan,NO) containsString:@"7250 RPM"]);
        r.fan.fault=1;r.fan.route=2;r.fan.stage=5;
        assert([hesFanSpeed(r.fan,NO) containsString:@"2 / 5"]);
        r.online=r.registry=1;r.power=2;r.routes=7;r.lookups=4;r.emptyLookups=3;
        assert([hesRgbDetail(YES,r) containsString:@"空列表 3"] &&
               [hesRgbProgress(YES,r) containsString:@"未发现"]);
        assert([hesRgbReceipt(r,0,0) containsString:@"尚未确认"]);
        puts("HES fan history, stale feedback, ADSP empty lookup and RGB legacy read length OK");
    }
}
