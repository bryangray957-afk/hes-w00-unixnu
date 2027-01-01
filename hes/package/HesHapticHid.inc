
// USB HID Usage Tables 1.2 § Haptics Page, Simple Haptic Controller.
// https://usb.org/sites/default/files/hut1_2.pdf#page=179
// Feature report lists are indexed by 1-based ordinals. Manual output
// never programs arbitrary RAM, custom waveform IDs, loops or overdrive.
extern "C" bool hes_haptic_request(unsigned,unsigned,unsigned);
class HesHapticHID : public IOHIDDevice {
    OSDeclareDefaultStructors(HesHapticHID)
    IOWorkLoop *loop=nullptr;
    unsigned side=0;
public:
    void select(unsigned value){side=value;}
    IOWorkLoop *getWorkLoop() const override{return loop;}
    OSString *newTransportString() const override{return OSString::withCString("I2C");}
    OSString *newProductString() const override{
        return OSString::withCString(side?"HES Left Haptics":"HES Right Haptics");
    }
    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override{
        if(!out)return kIOReturnBadArgument;
        static const unsigned char description[]={
            0x05,0x0e,0x09,0x01,0xa1,0x01, // haptics / simple controller
            0x09,0x10,0xa1,0x02,0x05,0x0a,0x19,1,0x29,3,
            0x15,0,0x27,0xff,0xff,0,0,0x75,16,0x95,3,0xb1,2,0xc0,
            0x05,0x0e,0x09,0x11,0xa1,0x02,0x05,0x0a,0x19,1,0x29,3,
            0x66,0x01,0x10,0x55,0x0d,0xb1,2,0xc0, // ms
            0x05,0x0e,0x65,0,0x55,0,0x75,8,0x95,1,
            0x09,0x21,0x15,1,0x25,3,0x91,2,
            0x09,0x23,0x15,0,0x25,100,0x91,2,0xc0
        };
        *out=IOBufferMemoryDescriptor::withBytes(description,sizeof description,kIODirectionNone);
        return *out?kIOReturnSuccess:kIOReturnNoMemory;
    }
    using IOHIDDevice::getReport;
    using IOHIDDevice::setReport;
    IOReturn getReport(IOMemoryDescriptor *report,IOHIDReportType type,IOOptionBits options) override{
        if(type!=kIOHIDReportTypeFeature || (options&255))return kIOReturnUnsupported;
        const uint16_t lists[]={0x1001,0x1002,0x1003,0,0,15};
        if(!report || report->getLength()<sizeof lists)return kIOReturnBadArgument;
        return report->writeBytes(0,lists,sizeof lists)==sizeof lists?kIOReturnSuccess:kIOReturnError;
    }
    IOReturn setReport(IOMemoryDescriptor *report,IOHIDReportType type,IOOptionBits options) override{
        if(type!=kIOHIDReportTypeOutput || (options&255))return kIOReturnUnsupported;
        uint8_t v[2];
        if(!report || report->getLength()!=sizeof v || report->readBytes(0,v,sizeof v)!=sizeof v ||
            v[0]<1 || v[0]>3 || v[1]>100)return kIOReturnBadArgument;
        return hes_haptic_request(side,v[0],v[1])?kIOReturnSuccess:kIOReturnBusy;
    }
    bool start(IOService *p) override{
        loop=IOWorkLoop::workLoop();
        return loop && setProperty("Built-In",true) && setProperty("PrimaryUsagePage",14u,32) &&
               setProperty("PrimaryUsage",1u,32) && setProperty("LocationID",0x48455334u+side,32) &&
               IOHIDDevice::start(p);
    }
    void stop(IOService *p) override{
        (void)hes_haptic_request(side,2,0);
        IOHIDDevice::stop(p);
    }
    void free() override{OSSafeReleaseNULL(loop);IOHIDDevice::free();}
};
OSDefineMetaClassAndStructors(HesHapticHID,IOHIDDevice)
extern "C" bool hes_haptic_hid(unsigned side){
    if(side>1)return false;
    auto *p=IOService::getResourceService();
    auto *v=new HesHapticHID;
    if(!v)return false;
    v->select(side);
    bool attached=false;
    if(!p || !v->init() || !(attached=v->attach(p)) || !v->start(p)){
        if(attached)v->detach(p);
        v->release();
        return false;
    }
    v->registerService();
    return true;
}
