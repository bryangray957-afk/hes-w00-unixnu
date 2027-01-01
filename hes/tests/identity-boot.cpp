// SPDX-License-Identifier: BSD-2-Clause-Patent
// Only the IORegistry and the UUID generator are doubles. The two
// callbacks and the HES validator are extracted from the patched XNU.
#include <cassert>
#include <cstring>
#include <string>
#include <map>
struct OSObject { virtual ~OSObject()=default; };
struct OSData:OSObject {
    std::string s;
    explicit OSData(std::string value):s(value){}
    const void *getBytesNoCopy()const{return s.data();}
    unsigned getLength()const{return unsigned(s.size());}
};
struct OSString:OSObject {
    std::string s;
    static OSString *withCString(const char *s){auto *r=new OSString;r->s=s;return r;}
    void release(){delete this;}
};
#define OSDynamicCast(T,x) dynamic_cast<T *>(x)
constexpr auto kIOPlatformSerialNumberKey="IOPlatformSerialNumber";
constexpr auto kIOPlatformUUIDKey="IOPlatformUUID";
constexpr int gIODTPlane=1;
struct IORegistryEntry:OSObject {
    std::map<std::string,OSObject *> properties;
    OSString value;
    unsigned refs=0,writes=0;
    bool fail=false;
    static IORegistryEntry *fromPath(const char *path,int plane);
    void release(){assert(refs);refs--;}
    OSObject *getProperty(const char *p){return properties[p];}
    bool setProperty(const char *p,const char *s){
        if(fail)return false;
        assert(!strcmp(p,kIOPlatformSerialNumberKey));
        value.s=s;properties[p]=&value;++writes;return true;
    }
    bool setProperty(const char *p,const OSString *s){return setProperty(p,s->s.c_str());}
};
static IORegistryEntry *chosen;
IORegistryEntry *IORegistryEntry::fromPath(const char *path,int plane){
    assert(!strcmp(path,"/chosen") && plane==gIODTPlane);
    if(chosen)++chosen->refs;
    return chosen;
}
extern bool gIOPlatformUUIDAndSerialDone;
struct IOPlatformExpertDevice:IORegistryEntry {
    OSString uuid;
    unsigned generated=0;
    void generatePlatformUUID(){
        ++generated;uuid.s="fixture";properties[kIOPlatformUUIDKey]=&uuid;
        gIOPlatformUUIDAndSerialDone=true;
    }
    void createNVRAM(){}
    void configureDefaults();
};
struct IOPlatformExpert {
    IOPlatformExpertDevice device;
    IORegistryEntry *getProvider(){return &device;}
    OSString *createSystemSerialNumberString(OSData *){assert(false);return nullptr;}
    void publishResource(const char *,OSObject *v){assert(v==&device.uuid);}
    void publishPlatformUUIDAndSerial();
};
/* XNU_CALLBACKS */
int main(){
    const std::string serial="01234567Abcdef89";
    for(unsigned scenario=0;scenario<12;scenario++){
        gIOPlatformUUIDAndSerialDone=false;
        IOPlatformExpert expert;
        auto &dev=expert.device;
        IORegistryEntry marker;
        OSData board(std::string("HES-W00",8)),number(serial+char(0)),other(std::string("stock",6));
        marker.properties["hes-display-model"]=&board;
        chosen=&marker;
        dev.properties["hes-unit-serial"]=&number;
        if(scenario==1)chosen=nullptr;
        if(scenario==2)board.s[6]='9';
        if(scenario==3)number.s[0]=' ';
        if(scenario==4)number.s.pop_back();
        if(scenario==5)number.s[16]='A';
        if(scenario==6)number.s[1]=0;
        if(scenario==7)dev.properties.erase("hes-unit-serial");
        if(scenario==8)dev.properties["serial-number"]=&other;
        if(scenario==9)dev.fail=true;
        if(scenario==10)dev.properties["hes-unit-serial"]=&dev.uuid;
        if(scenario==11)number.s+=char(0);
        dev.configureDefaults();
        assert(gIOPlatformUUIDAndSerialDone && dev.generated==1);
        if(!scenario)assert(dev.value.s==(MODERN?serial:""));
        dev.fail=false;
        expert.publishPlatformUUIDAndSerial();
        expert.publishPlatformUUIDAndSerial();
        assert(dev.uuid.s=="fixture" && dev.generated==1 && !marker.refs);
        bool valid=MODERN && (!scenario || scenario==9);
        assert(dev.value.s==(valid?serial:scenario==8?"stock":""));
        assert(dev.writes==unsigned(valid || scenario==8));
    }
}
