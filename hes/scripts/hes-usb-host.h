// SPDX-License-Identifier: BSD-2-Clause-Patent
// The USB interface alone is opened normally. Never seize the device,
// reset it or issue vendor requests on the existing diagnostic pipe.
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/usb/IOUSBLib.h>

static IOUSBInterfaceInterface500 **link_if;
static UInt8 pipes[2];
static int claimed,selected;

static void *plugin_for(io_service_t service,CFUUIDRef user,CFUUIDRef uuid){
    IOCFPlugInInterface **plugin=NULL;
    SInt32 score=0;
    void *result=NULL;
    if(IOCreatePlugInInterfaceForService(service,user,kIOCFPlugInInterfaceID,
                                        &plugin,&score) || !plugin)return NULL;
    HRESULT hr=(*plugin)->QueryInterface(plugin,CFUUIDGetUUIDBytes(uuid),&result);
    IODestroyPlugInInterface(plugin);
    return hr?NULL:result;
}
static int is_device(IOUSBDeviceInterface500 **dev){
    UInt16 vendor,product;
    IOUSBConfigurationDescriptorPtr d=NULL;
    if((*dev)->GetDeviceVendor(dev,&vendor) || vendor!=HES_BULK_VID ||
       (*dev)->GetDeviceProduct(dev,&product) || product!=HES_BULK_PID ||
       (*dev)->GetConfigurationDescriptorPtr(dev,0,&d) || !d)return 0;
    // Exclude other users of the shared test VID/PID before claiming an interface.
    const uint8_t *p=(const uint8_t *)d;
    const uint8_t interfaces[]={
        9,4,0,0,0,255,0,0,0,
        9,4,0,HES_BULK_ALT,2,255,HES_BULK_SUBCLASS,HES_BULK_PROTOCOL,0
    };
    if(p[0]!=9 || p[1]!=2 || (p[2]!=41 && p[2]!=53) || p[3] ||
       p[4]!=1 || p[5]!=1 || memcmp(p+9,interfaces,sizeof interfaces))return 0;
    for(unsigned i=0;i<2;i++){
        const uint8_t *ep=p+27+(p[2]==53?13:7)*i;
        if(ep[0]!=7 || ep[1]!=5 || ep[2]!=(i?HES_BULK_IN:HES_BULK_OUT) ||
           ep[3]!=2 || (p[2]==53 && (ep[7]!=6 || ep[8]!=48)))return 0;
    }
    return 1;
}
// SetAlternateInterface can return as soon as the status packet is on
// the wire. HES commits that change in the EP0 completion handler and
// programs the two bulk endpoints before serving the next SETUP. Read
// the live interface (not the host stack's cached alternate) before
// issuing the first OUT. No timer, interface seizure or device reset.
static int confirm_control(IOUSBInterfaceInterface500 **p,UInt8 type,UInt8 request,
                           UInt16 index,UInt16 size,UInt8 expected){
    UInt8 reply[2]={0xff,0xff};
    IOUSBDevRequestTO q={0};
    q.bmRequestType=type;q.bRequest=request;q.wIndex=index;
    q.pData=reply;q.wLength=size;
    q.noDataTimeout=1000;q.completionTimeout=1500;
    IOReturn rc=(*p)->ControlRequestTO(p,0,&q);
    if(rc || q.wLenDone!=size || reply[0]!=expected || (size==2 && reply[1])){
        fprintf(stderr,"USB 接口未就绪，请求 0x%02x，端点 0x%02x，返回 0x%08x，收到 %u 字节\n",
                request,index,rc,(unsigned)q.wLenDone);
        return 0;
    }
    return 1;
}
static int confirm_endpoints(IOUSBInterfaceInterface500 **p){
    return confirm_control(p,0x81,10,0,1,HES_BULK_ALT) &&
           confirm_control(p,0x82,0,HES_BULK_OUT,2,0) &&
           confirm_control(p,0x82,0,HES_BULK_IN,2,0);
}
static int acquire(IOUSBDeviceInterface500 **dev){
    IOUSBFindInterfaceRequest req={255,0xffff,0xffff,0xffff};
    io_iterator_t it=0;
    if((*dev)->CreateInterfaceIterator(dev,&req,&it))return 0;
    io_service_t service=IOIteratorNext(it);
    IOObjectRelease(it);
    if(!service)return 0;
    link_if=plugin_for(service,kIOUSBInterfaceUserClientTypeID,kIOUSBInterfaceInterfaceID500);
    IOObjectRelease(service);
    IOUSBInterfaceInterface500 **p=link_if;
    UInt8 n,alt;
    if(!p || (*p)->GetInterfaceNumber(p,&n) || n || (*p)->USBInterfaceOpen(p))return 0;
    claimed=1;
    // is_device() already verified both descriptors. A previous utility
    // may have died in alt 1. Only reset it after an exclusive open.
    if((*p)->GetAlternateSetting(p,&alt) || (alt && alt!=HES_BULK_ALT))return 0;
    if(alt && (*p)->SetAlternateInterface(p,0))return 0;
    if((*p)->SetAlternateInterface(p,HES_BULK_ALT))return 0;
    selected=1;
    UInt8 count;
    if((*p)->GetNumEndpoints(p,&count) || count!=2)return 0;
    for(UInt8 r=1;r<=count;r++){
        UInt8 dir,no,type,interval;
        UInt16 max;
        if((*p)->GetPipeProperties(p,r,&dir,&no,&type,&max,&interval) ||
           dir>1 || pipes[dir] || no!=1 || type!=kUSBBulk ||
           (max!=64 && max!=512 && max!=1024))return 0;
        pipes[dir]=r;
    }
    return pipes[0] && pipes[1] && confirm_endpoints(p);
}
static int connect_link(void){
    CFMutableDictionaryRef match=IOServiceMatching("IOUSBHostDevice");
    if(!match)return 0;
    CFMutableDictionaryRef filter=CFDictionaryCreateMutable(NULL,2,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
    if(!filter){CFRelease(match);return 0;}
    int ids[2]={HES_BULK_VID,HES_BULK_PID};
    for(unsigned i=0;i<2;i++){
        CFNumberRef num=CFNumberCreate(NULL,kCFNumberIntType,ids+i);
        CFDictionarySetValue(filter,i?CFSTR("idProduct"):CFSTR("idVendor"),num);
        CFRelease(num);
    }
    CFDictionarySetValue(match,CFSTR(kIOPropertyMatchKey),filter);CFRelease(filter);
    io_iterator_t it=0;
    if(IOServiceGetMatchingServices(kIOMainPortDefault,match,&it))return 0;
    IOUSBDeviceInterface500 **found=NULL;
    for(io_service_t s;(s=IOIteratorNext(it));){
        IOUSBDeviceInterface500 **dev=plugin_for(s,kIOUSBDeviceUserClientTypeID,kIOUSBDeviceInterfaceID500);
        IOObjectRelease(s);
        if(!dev)continue;
        if(!is_device(dev)){(*dev)->Release(dev);continue;}
        if(found){
            (*found)->Release(found);(*dev)->Release(dev);
            IOObjectRelease(it);fprintf(stderr,"检测到多台支持传输的平板。\n");return 0;
        }
        found=dev;
    }
    IOObjectRelease(it);
    if(!found)return 0;
    int ok=acquire(found);
    (*found)->Release(found);
    return ok;
}
static void disconnect_link(void){
    IOUSBInterfaceInterface500 **p=link_if;
    if(!p)return;
    if(selected && (*p)->SetAlternateInterface(p,0))fprintf(stderr,"传输接口未能复位，请重新接线。\n");
    if(claimed)(*p)->USBInterfaceClose(p);
    (*p)->Release(p);link_if=NULL;
    claimed=selected=0;pipes[0]=pipes[1]=0;
}
static int exchange_block(int sending,void *block){
    IOUSBInterfaceInterface500 **p=link_if;
    UInt32 n=HES_BULK_BLOCK;
    IOReturn result=sending?(*p)->WritePipeTO(p,pipes[0],block,n,45000,50000):
                            (*p)->ReadPipeTO(p,pipes[1],block,&n,45000,50000);
    if(result || n!=HES_BULK_BLOCK){
        fprintf(stderr,"USB %s 端点传输失败 0x%08x，完成 %u 字节\n",
                sending?"OUT":"IN",result,result?0:n);
        return 0;
    }
    return 1;
}
