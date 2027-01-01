#pragma once
// Read only the public aggregate ages. No coordinates, identifiers, keyboard
// reports or user data. Both properties may be unavailable on the guest.
namespace hes {
struct HidActivity {
    unsigned down=0,up=0,skip=0;
    bool seen=false;
    bool due(unsigned nextDown,unsigned nextUp){
        if(skip){--skip;return false;}
        if(seen && down==nextDown && up==nextUp)return false;
        seen=true;
        down=nextDown;
        up=nextUp;
        skip=2;
        return true;
    }
    static unsigned ageMs(uint64_t ns){
        const auto ms=ns/1000000;
        return ms>=~0u ? ~0u : unsigned(ms);
    }
    // IOHIDSystem::_cursorStateSerializerCallback exports "s.uuuuuu".
    static unsigned moveMs(const char *p){
        if(!p || *p<'0' || *p>'9')return ~0u;
        unsigned seconds=0;
        for(;*p>='0' && *p<='9';++p){
            if(seconds>429496u)return ~0u;
            seconds=seconds*10+unsigned(*p-'0');
        }
        if(*p++!='.')return ~0u;
        unsigned us=0;
        for(unsigned k=0;k<6;k++){
            if(*p<'0' || *p>'9')return ~0u;
            us=us*10+unsigned(*p++-'0');
        }
        if(*p)return ~0u;
        return ageMs(uint64_t(seconds)*1000000000ull+uint64_t(us)*1000);
    }
    static OSObject *property(IOService *s,const char *key){
        OSObject *obj=s->copyProperty(key);
        if(!obj)return nullptr;
        OSSerialize *buffer=OSSerialize::withCapacity(512);
        OSObject *value=nullptr;
        if(buffer && obj->serialize(buffer) && buffer->getLength()<=2048)
            value=OSUnserializeXML(buffer->text(),buffer->getLength(),nullptr);
        OSSafeReleaseNULL(buffer);
        obj->release();
        return value;
    }
    static void read(unsigned &idle,unsigned &move){
        idle=move=~0u;
        OSDictionary *match=IOService::serviceMatching("IOHIDSystem");
        IOService *system=match?IOService::copyMatchingService(match):nullptr;
        OSSafeReleaseNULL(match);
        if(!system)return;
        if(!system->isInactive()){
            auto a=property(system,"HIDIdleTime");
            auto b=property(system,"CursorState");
            if(auto number=OSDynamicCast(OSNumber,a))idle=ageMs(number->unsigned64BitValue());
            if(auto dict=OSDynamicCast(OSDictionary,b)){
                if(auto str=OSDynamicCast(OSString,dict->getObject("LastMoveCursor (Seconds ago)")))
                    move=moveMs(str->getCStringNoCopy());
            }
            OSSafeReleaseNULL(b);
            OSSafeReleaseNULL(a);
        }
        system->release();
    }
};
}
