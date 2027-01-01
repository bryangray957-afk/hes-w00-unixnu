// Exercise the exact kernel sampler, including unavailable IOHIDSystem properties.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>

struct OSSerialize;
struct OSObject {
    unsigned refs=1;
    virtual ~OSObject(){assert(refs==1);}
    void retain(){++refs;}
    void release(){assert(refs>1);--refs;}
    bool serialize(OSSerialize *);
};
struct OSNumber : OSObject {
    uint64_t v=0;
    uint64_t unsigned64BitValue(){return v;}
} age;
struct OSString : OSObject {
    const char *v=nullptr;
    const char *getCStringNoCopy(){return v;}
} timeString;
struct OSDictionary : OSObject {
    OSObject *value=nullptr;
    OSObject *getObject(const char *k){
        assert(!strcmp(k,"LastMoveCursor (Seconds ago)"));
        return value;
    }
} state,match;
bool canMatch=true,present=true,inactive=false,canAlloc=true,canSerialize=true,canParse=true;
unsigned length=512;
OSObject *source=nullptr,*idleSource=nullptr,*cursorSource=nullptr;
struct OSSerialize : OSObject {
    static OSSerialize *withCapacity(unsigned capacity);
    const char *text(){return "stub";}
    unsigned getLength(){return length;}
} serial;
OSSerialize *OSSerialize::withCapacity(unsigned capacity){
    assert(capacity==512);
    if(!canAlloc)return nullptr;
    serial.retain();return &serial;
}
bool OSObject::serialize(OSSerialize *s){
    assert(s==&serial);
    source=this;return canSerialize;
}
OSObject *OSUnserializeXML(const char *s,unsigned len,void *){
    assert(!strcmp(s,"stub") && len==length && len<=2048);
    if(!canParse)return nullptr;
    source->retain();return source;
}
struct IOService : OSObject {
    static OSDictionary *serviceMatching(const char *k){
        assert(!strcmp(k,"IOHIDSystem"));
        if(!canMatch)return nullptr;
        match.retain();return &match;
    }
    static IOService *copyMatchingService(OSDictionary *d);
    bool isInactive(){return inactive;}
    OSObject *copyProperty(const char *k){
        assert(!inactive && (!strcmp(k,"HIDIdleTime") || !strcmp(k,"CursorState")));
        auto p=!strcmp(k,"HIDIdleTime")?idleSource:cursorSource;
        if(p)p->retain();
        return p;
    }
} systemService;
IOService *IOService::copyMatchingService(OSDictionary *d){
    assert(d==&match);
    if(!present)return nullptr;
    systemService.retain();return &systemService;
}
#define OSDynamicCast(T,obj) dynamic_cast<T *>(obj)
#define OSSafeReleaseNULL(obj) do{if(obj)(obj)->release();obj=nullptr;}while(0)
#include "../package/HesHidActivity.h"

int main(){
    using A=hes::HidActivity;
    constexpr unsigned missing=~0u;
    A a{};
    assert(a.due(0,0));
    assert(!a.due(1,0) && !a.due(1,1) && a.due(1,1));
    for(int i=0;i<20;++i)assert(!a.due(1,1));
    assert(a.due(2,1));
    assert(!a.due(2,1) && !a.due(2,1) && a.due(2,2));
    assert(A::ageMs(UINT64_MAX)==missing && A::ageMs(999999)==0);
    assert(A::moveMs(nullptr)==missing && A::moveMs("0.000999")==0);
    assert(A::moveMs("4294967.294999")==missing-1 && A::moveMs("4294967.295000")==missing);
    const char *invalid[]={"","0","0.","-1.123456","12.3456","1.2345678","1.234567x",
                           "1.34xy00","999999999999999.000000",".600000"};
    for(auto s:invalid)assert(A::moveMs(s)==missing);
    auto check=[](unsigned idleExpected,unsigned moveExpected){
        unsigned idle=0,move=0;
        A::read(idle,move);
        assert(idle==idleExpected && move==moveExpected);
        assert(age.refs==1 && state.refs==1 && match.refs==1 && systemService.refs==1);
        assert(serial.refs==1 && timeString.refs==1);
    };
    check(missing,missing);
    age.v=5000999;idleSource=&age;
    check(5,missing);
    cursorSource=&state;state.value=&age;
    check(5,missing);
    state.value=&timeString;timeString.v="12.345678";
    check(5,12345);
    idleSource=&state;check(missing,12345);idleSource=&age;
    canMatch=false;check(missing,missing);canMatch=true;
    present=false;check(missing,missing);present=true;
    inactive=true;check(missing,missing);inactive=false;
    canAlloc=false;check(missing,missing);canAlloc=true;
    canSerialize=false;check(missing,missing);canSerialize=true;
    canParse=false;check(missing,missing);canParse=true;
    length=2049;check(missing,missing);length=2048;check(5,12345);
    puts("HID activity timing, ages, missing properties, bounds and ownership OK");
}
