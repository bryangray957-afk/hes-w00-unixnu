
// Built with the version-pinned IOHIDDevice ABI adapter used by the touch
// driver. Separate metaclass: no keyboard/touch callbacks or auto-rotation.
extern "C" unsigned hes_motion_interval(unsigned,unsigned,bool);
class HesMotionHID : public IOHIDDevice {
    OSDeclareDefaultStructors(HesMotionHID)
    IOWorkLoop *loop=nullptr;
    IOBufferMemoryDescriptor *buffer=nullptr;
    unsigned kind=0;
public:
    void select(unsigned value){kind=value;}
    IOWorkLoop *getWorkLoop() const override{return loop;}
    OSString *newTransportString() const override{return OSString::withCString("SPI");}
    OSString *newProductString() const override{
        return OSString::withCString(kind?"HES BMI3x0 Gyroscope":"HES BMI3x0 Accelerometer");
    }
    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override{
        if(!out)return kIOReturnBadArgument;
        const auto first=static_cast<uint8_t>(kind?0x57:0x53);
        const uint8_t desc[]={
            0x05,0x20,0x09,static_cast<uint8_t>(kind?0x76:0x73),0xa1,0x01,
            // IOHIDSensorPropertyReportInterval (us), 0 stops the stream.
            0x0a,0x0e,0x03,0x15,0,0x27,0x50,0xc3,0,0,0x75,32,0x95,1,0xb1,2,
            // Motion axes, signed 32-bit. g or degrees/s, exponent -3.
            0x17,0,0x80,0xc1,0xff,0x27,0,0x80,0x3e,0,0x55,0x0d,
            0x0a,first,4,0x0a,static_cast<uint8_t>(first+1),4,
            0x0a,static_cast<uint8_t>(first+2),4,0x95,3,0x81,2,0xc0
        };
        *out=IOBufferMemoryDescriptor::withBytes(desc,sizeof desc,kIODirectionNone);
        return *out?kIOReturnSuccess:kIOReturnNoMemory;
    }
    using IOHIDDevice::getReport;
    using IOHIDDevice::setReport;
    IOReturn getReport(IOMemoryDescriptor *report,IOHIDReportType type,IOOptionBits options) override{
        if(type!=kIOHIDReportTypeFeature || (options&255))return kIOReturnUnsupported;
        if(!report || report->getLength()<4)return kIOReturnBadArgument;
        uint32_t v=hes_motion_interval(kind,0,false);
        return report->writeBytes(0,&v,sizeof v)==sizeof v?kIOReturnSuccess:kIOReturnError;
    }
    IOReturn setReport(IOMemoryDescriptor *report,IOHIDReportType type,IOOptionBits options) override{
        if(type!=kIOHIDReportTypeFeature || (options&255))return kIOReturnUnsupported;
        uint32_t us=0;
        if(!report || report->getLength()!=sizeof us || report->readBytes(0,&us,sizeof us)!=sizeof us)
            return kIOReturnBadArgument;
        hes_motion_interval(kind,us,true);
        return kIOReturnSuccess;
    }
    bool start(IOService *parent) override{
        loop=IOWorkLoop::workLoop();
        uint32_t zero[3]={};
        buffer=IOBufferMemoryDescriptor::withBytes(zero,sizeof zero,kIODirectionNone);
        if(!loop || !buffer || !setProperty("HIDDefaultBehavior",true) ||
           !setProperty("Built-In",true) ||
           !setProperty("PrimaryUsagePage",0x20u,32) ||
           !setProperty("PrimaryUsage",kind?0x76u:0x73u,32) ||
           !setProperty("LocationID",0x48455330u+kind,32) ||
           !setProperty("IOProbeScore",50000u,32))return false;
        return IOHIDDevice::start(parent);
    }
    void stop(IOService *p) override{
        hes_motion_interval(kind,0,true);
        IOHIDDevice::stop(p);
    }
    void free() override{
        OSSafeReleaseNULL(buffer);OSSafeReleaseNULL(loop);
        IOHIDDevice::free();
    }
    bool publish(const void *xyz){
        return !isInactive() && buffer->writeBytes(0,xyz,12)==12 &&
               handleReport(buffer,kIOHIDReportTypeInput,0)==kIOReturnSuccess;
    }
};
OSDefineMetaClassAndStructors(HesMotionHID,IOHIDDevice)
// Called exclusively by the motion worker after an source ID
// match and a complete, finite XYZ packet. No device for an absent sensor.
extern "C" bool hes_motion_hid(unsigned kind,const void *sample,unsigned bytes){
    static HesMotionHID *devices[2];
    if(kind>1 || !sample || bytes!=12)return false;
    auto *&s=devices[kind];
    if(!s){
        auto *p=IOService::getResourceService();
        bool attached=false;
        auto *v=new HesMotionHID;
        if(!v)return false;
        v->select(kind);
        if(!p || !v->init() || !(attached=v->attach(p)) || !v->start(p)){
            if(attached)v->detach(p);
            v->release();
            return false;
        }
        s=v;s->registerService();
    }
    return s->publish(sample);
}
