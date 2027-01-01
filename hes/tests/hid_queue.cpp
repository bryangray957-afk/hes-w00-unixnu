// Mock the public registry and serializer boundary. Exercise the same tree
// traversal, ownership, state changes and USB snapshot code as the kernel.
#include <cassert>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>
struct OSSerialize;
struct OSObject {
    unsigned refs=1;
    virtual ~OSObject(){assert(refs==1);}
    virtual bool serialize(OSSerialize *){return true;}
    void retain(){++refs;}
    void release(){assert(refs>1);--refs;}
};
struct OSNumber : OSObject {
    uint64_t v=0;
    uint64_t unsigned64BitValue(){return v;}
    unsigned unsigned32BitValue(){return unsigned(v);}
};
struct OSDictionary : OSObject {
    std::map<std::string,OSObject *> items;
    OSObject *getObject(const char *k){return items[k];}
};
static OSDictionary dict,ring;
struct OSSerialize : OSObject {
    static OSSerialize *withCapacity(unsigned){
        static OSSerialize s;
        s.retain();return &s;
    }
    unsigned getLength(){return 2;}
    const char *text(){return "-";}
};
OSObject *OSUnserializeXML(const char *s,unsigned len,void *){
    assert(len==2 && !strcmp(s,"-"));
    dict.retain();return &dict;
}
constexpr int gIOServicePlane=1;
struct OSIterator {
    std::vector<OSObject *> children;
    unsigned next=0;
    OSObject *getNextObject(){return next<children.size()?children[next++]:nullptr;}
    bool isValid(){return true;}
    void release(){delete this;}
};
struct IOService : OSObject {
    const char *kind;
    uint64_t id;
    bool inactive=false,opened=true,debug=true;
    std::vector<OSObject *> children;
    IOService(const char *k,uint64_t n):kind(k),id(n){}
    bool metaCast(const char *k){return !strcmp(k,kind);}
    bool isInactive(){return inactive;}
    bool isOpen(IOService *client=nullptr){return opened && (!client || client->opened);}
    uint64_t getRegistryEntryID(){return id;}
    OSIterator *getChildIterator(int){return new OSIterator{children};}
    OSObject *copyProperty(const char *key){
        assert(!strcmp(key,"DebugState"));
        if(!debug)return nullptr;
        dict.retain();return &dict;
    }
};
#define OSDynamicCast(T,obj) dynamic_cast<T *>(obj)
#define OSSafeReleaseNULL(obj) do{if(obj)(obj)->release();obj=nullptr;}while(0)
#include "../package/HesHidQueue.h"
using Q=hes::HidQueue;
int main(){
    IOService root("digitizer",1),interface("IOHIDInterface",2),service("IOHIDEventService",3),
              client("IOHIDEventServiceUserClient",4),other("IOHIDEventServiceUserClient",5);
    OSNumber head,tail,attempts,drops,wakes;
    Q q{};
    unsigned words[7]{};
    auto sample=[&](Q::State expected){
        unsigned v[5]{};
        uint64_t sid=0,cid=0;
        bool driver=false;
        auto state=Q::inspect(&root,sid,cid,v,&driver);
        if(state==Q::Ready)assert(driver==service.metaCast("IOHIDEventDriver"));
        assert(state==expected);
        q.publish(state,sid,cid,v);
        assert(q.snapshot(words) && (words[1]&255)==state);
        for(auto p:{&root,&interface,&service,&client,&other})assert(p->refs==1);
        if(state!=Q::Ready)for(int i=2;i<7;i++)assert(!words[i]);
        return words[1]>>8;
    };
    assert(q.snapshot(words) && !words[0] && !words[1]);
    root.inactive=true;sample(Q::NoSink);root.inactive=false;
    root.children={&interface};sample(Q::NoService);
    interface.children={&service};service.opened=false;sample(Q::Closed);
    service.opened=true;sample(Q::NoOpenClient);
    service.children={&client,&other};sample(Q::Ambiguous);
    other.opened=false;client.debug=false;sample(Q::NoDebug);
    client.debug=true;sample(Q::NoQueue);
    dict.items["EventQueue"]=&ring;sample(Q::Unstable);
    ring.items={{"head",&head},{"tail",&tail},{"NotificationCount",&wakes}};
    auto epoch=sample(Q::Ready);
    service.kind="IOHIDEventDriver";
    assert(sample(Q::Ready)==epoch);
    for(int i=2;i<7;i++)assert(!words[i]);
    dict.items["EnqueueEventCount"]=&attempts;
    dict.items["DroppedEventCount"]=&drops;
    head.v=4;tail.v=2;attempts.v=12;drops.v=3;wakes.v=5;
    assert(sample(Q::Ready)==epoch);
    assert(words[2]==12 && words[3]==3 && words[4]==4 && words[5]==2 && words[6]==5);
    client.id+=1ull<<32;assert(sample(Q::Ready)==epoch+1);
    service.id++;assert(sample(Q::Ready)==epoch+2);
    client.inactive=true;sample(Q::NoOpenClient);client.inactive=false;
    assert(sample(Q::Ready)==epoch+4);
    head.v=0;tail.v=0;assert(sample(Q::Ready)==epoch+4);
    wakes.v=1;assert(sample(Q::Ready)==epoch+5);
    drops.v=13;sample(Q::Unstable);drops.v=3;
    attempts.v=1ull<<32;sample(Q::Unstable);attempts.v=12;
    dict.items["EnqueueEventCount"]=nullptr;dict.items["LastEventTime"]=&wakes;sample(Q::Unstable);
    root.children.assign(65,&interface);
    interface.children.clear();sample(Q::Unstable);
    q.version=1;
    words[0]=55;assert(!q.snapshot(words) && words[0]==55);
    Q concurrent{};
    std::thread writer([&](){
        for(unsigned i=1;i<=100000;i++){
            unsigned v[]={i,i,i,i,i};
            concurrent.publish(Q::Ready,1,2,v);
        }
    });
    for(unsigned i=0;i<100000;i++)
        if(concurrent.snapshot(words))
            for(int j=2;j<7;j++)assert(words[j]==words[0]);
    writer.join();
    assert(concurrent.snapshot(words) && words[0]==100000);
}
