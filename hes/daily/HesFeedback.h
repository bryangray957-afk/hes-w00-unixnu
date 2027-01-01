// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#import <IOKit/hid/IOHIDDevice.h>
#import <IOKit/IOKitLib.h>
#import <Foundation/Foundation.h>
#include <stdint.h>

// Only the two on-board HES HID controllers, never a generic user's
// keyboard, gamepad, mouse or an accessory advertising Haptics usage.
static BOOL hesActuatorMatches(NSDictionary *props,unsigned side){
    if(side>1 || ![props isKindOfClass:NSDictionary.class])return NO;
    return [props[@"LocationID"] isEqual:@(0x48455334u+side)] &&
           [props[@"Built-In"] isEqual:@YES] && [props[@"PrimaryUsagePage"] isEqual:@14] &&
           [props[@"PrimaryUsage"] isEqual:@1] && [props[@"Transport"] isEqual:@"I2C"] &&
           [props[@"Product"] isEqual:(side?@"HES Left Haptics":@"HES Right Haptics")];
}
static IOReturn hesClickOnce(unsigned side){
    if(side>1)return kIOReturnBadArgument;
    io_iterator_t it=IO_OBJECT_NULL;
    CFMutableDictionaryRef match=IOServiceMatching("HesHapticHID");
    if(!match)return kIOReturnNoMemory;
    IOReturn result=IOServiceGetMatchingServices(kIOMainPortDefault,match,&it);
    if(result!=kIOReturnSuccess)return result;
    io_service_t unit=IO_OBJECT_NULL,s;
    while((s=IOIteratorNext(it))){
        CFMutableDictionaryRef props=NULL;
        if(IORegistryEntryCreateCFProperties(s,&props,kCFAllocatorDefault,0)==KERN_SUCCESS &&
           hesActuatorMatches((__bridge NSDictionary *)props,side)){
            if(unit)result=kIOReturnExclusiveAccess;
            else {unit=s;s=IO_OBJECT_NULL;}
        }
        if(props)CFRelease(props);
        if(s)IOObjectRelease(s);
    }
    if(!IOIteratorIsValid(it))result=kIOReturnNotReady;
    IOObjectRelease(it);
    if(!unit)return kIOReturnNotFound;
    IOHIDDeviceRef hid=result==kIOReturnSuccess?IOHIDDeviceCreate(kCFAllocatorDefault,unit):NULL;
    IOObjectRelease(unit);
    if(!hid)return result==kIOReturnSuccess?kIOReturnNotReady:result;
    result=IOHIDDeviceOpen(hid,kIOHIDOptionsTypeNone);
    if(result==kIOReturnSuccess){
        // Manual trigger, one 15 ms wave. HID 100 maps to the driver's
        // existing cap of 32/128 in battery bypass, with no looping.
        const uint8_t report[2]={3,100};
        result=IOHIDDeviceSetReport(hid,kIOHIDReportTypeOutput,0,report,sizeof report);
        IOHIDDeviceClose(hid,kIOHIDOptionsTypeNone);
    }
    CFRelease(hid);
    return result;
}
