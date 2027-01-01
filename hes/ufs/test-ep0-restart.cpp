#include "../usb/trial192.h"
#include "../usb/cb3_243.h"
#include <cassert>
#include <initializer_list>

using namespace hesusb;

struct SetupPort {
    Trb162::Page transfer{};
    unsigned command=0;
    bool readCmd(unsigned ep,unsigned &out){out=command;return ep==0;}
    bool writeParam(unsigned ep,unsigned,unsigned){return ep==0;}
    bool writeCmd(unsigned ep,unsigned value){command=6;return ep==0 && value==0x406;}
    void waitOneUs(){assert(false);}
};
static void idleControl(){
    SetupPort port;
    Control160 ctrl;
    Command163 queue(true);
    ControlDeadline243 window;
    assert(!queue.waitingSetup() && queue.connect(port) && queue.waitingSetup());
    ctrl.address=20;
    ctrl.config=1;
    assert(window.pauseMs(1000,1000,true,ctrl,queue)==1 && !window.quiet);
    window.observe(1701,ctrl.address,1);
    for(unsigned i=0;i<512;++i)assert(window.pauseMs(i,i,true,ctrl,queue)==1);
    for(unsigned tick=0;tick<256;tick++){
        for(unsigned left=1;left<=9;++left){
            unsigned n=window.pauseMs(window.limit-left,tick,true,ctrl,queue);
            assert(n>=1 && n<=left && n<=4 && (tick&127)+n<=128);
            assert(n==4 || n==left || (tick&127)+n==128);
        }
    }
    unsigned calls=0,checks=0;
    for(unsigned elapsed=1701;elapsed<window.limit;){
        if(!(elapsed&127))++checks;
        ++calls;
        elapsed+=window.pauseMs(elapsed,elapsed,true,ctrl,queue);
        assert(elapsed<=window.limit);
    }
    assert(calls==600001 && checks==18750);
    for(unsigned fault=0;fault<6;fault++){
        bool connected=fault!=0;
        window.quiet=512;
        ctrl.address=fault==1?0:20;
        ctrl.config=fault==2?0:1;
        ctrl.pending=fault==3?Control160::setConfig:Control160::none;
        if(fault==4)port.transfer.ctrl&=~1u;
        if(fault==5){port.transfer.ctrl|=1u;assert(!queue.cancel());}
        assert(window.pauseMs(8000,8000,connected,ctrl,queue)==1 && !window.quiet);
    }
}
struct TestPort {
    unsigned count=0,fail=0,events=0;
    unsigned pending(){return events;}
    bool next(){return ++count!=fail;}
    bool halt(){assert(count==1);return next();}
    bool halted(){assert(count==2 || count==6);return next();}
    bool arm(){assert(count==8);return next();}
};
static void lateAttach(){
    for(unsigned stage:{10u,15u}){
        ControlDeadline243 clock;
        Command163 queue(true);
        const bool rearmed=stage==10;
        assert(!clock.attachMs(255,255,stage,rearmed,false,0,queue));
        assert(!clock.attachMs(256,256,10,false,false,0,queue));
        assert(!clock.attachMs(256,256,17,true,false,0,queue));
        assert(!clock.attachMs(256,256,stage,true,true,0,queue));
        assert(!clock.attachMs(256,256,stage,true,false,0xc23,queue));
        queue.error=Command163::reset;
        assert(!clock.attachMs(256,256,stage,true,false,0,queue));
        queue.error=Command163::ok;
        queue.firstOut=6;
        assert(!clock.attachMs(256,256,stage,true,false,0,queue));
        queue.firstOut=0;
        const unsigned begin=256;
        unsigned elapsed=begin,tick=509,checks=0;
        while(unsigned ms=clock.attachMs(elapsed,tick,stage,rearmed,false,0,queue)){
            if(!(tick&127))++checks;
            assert(ms<=4 && ms+(tick&127)<=128);
            tick+=ms;
            elapsed+=ms;
            assert(clock.limit-elapsed==40000-begin);
            if(clock.attachWait>=120000 && clock.attachWait<120004){
                auto active=clock;
                active.observe(elapsed,20,0);
                assert(!active.attachMs(elapsed,tick,stage,true,false,0,queue));
                assert(active.limit==elapsed+40000);
                active.observe(elapsed+3,20,1);
                assert(!active.attachMs(elapsed+3,tick,stage,true,false,0,queue));
                assert(active.limit==elapsed+3+2400000);
            }
        }
        assert(checks==(tick-1)/128-508/128);
        assert(clock.attachWait==300000 && clock.limit==340000);
        assert(!clock.attachMs(elapsed,tick,15,true,false,0,queue));
    }
}
static void prearmedSetup(){
    for(unsigned variant=0;variant<=11;variant++){
        ControlDeadline243 clock;
        SetupPort io;
        Command163 queue(true);
        assert(queue.connect(io) && queue.waitingSetup());
        auto &page=io.transfer;
        assert(clock.attachMs(256,256,10,true,false,page.ctrl,queue,true)==4);
        assert(!clock.attachMs(260,260,10,false,false,page.ctrl,queue,true));
        assert(!clock.attachMs(260,260,15,true,false,page.ctrl,queue,true));
        assert(!clock.attachMs(260,260,10,true,true,page.ctrl,queue,true));
        clock.observe(260,7,0);
        assert(!clock.attachMs(261,261,10,true,false,page.ctrl,queue,true));
        TestPort port;
        unsigned ring[1024]{};
        if(variant==1)page.lo=0;
        if(variant==2)page.hi=1;
        if(variant==3)page.size=7;
        if(variant==4)page.ctrl=0xc22;
        if(variant==5)port.events=4;
        if(variant==6)queue.firstOut=0;
        if(variant==7)queue.error=Command163::timeout;
        auto done=restartStream243(10,variant==8,variant==9,variant==10,port,
            [&](){return port.next();},[&](){return port.next();},ring,page,
            queue.firstOut,queue.error,false,variant!=11);
        if(variant)assert(done==10 && !port.count);
        else assert(!done && !page.ctrl && port.count==10);
    }
}
static void hostApproval(){
    SetupPort port;
    Command163 queue(true);
    Control160 ctrl;
    ControlDeadline243 window;
    window.waitForHost=true;
    assert(queue.connect(port) && queue.waitingSetup());
    window.observe(2,0,0);
    assert(window.limit==40000);
    ctrl.address=23;
    window.observe(48,ctrl.address,0);
    assert(window.limit==300048);
    const unsigned expires=window.limit;
    for(unsigned elapsed=48;elapsed<expires;){
        if(elapsed>47000){
            window.observe(elapsed,0,0);
            window.observe(elapsed,ctrl.address,0);
            assert(window.limit==expires);
        }
        unsigned ms=window.pauseMs(elapsed,elapsed,true,ctrl,queue);
        assert(ms && ms<=4 && (elapsed&127)+ms<=128 && elapsed+ms<=expires);
        if(elapsed>51200 && elapsed+4<=expires && (elapsed&127)<=124)assert(ms==4);
        elapsed+=ms;
    }
    assert(!window.configured && !ctrl.config);
    assert(window.approvalIdle(0x41,ctrl,queue));
    assert(!window.approvalIdle(0x40,ctrl,queue));
    ctrl.pending=Control160::setConfig;
    assert(!window.approvalIdle(0x41,ctrl,queue));
    assert(window.pauseMs(51000,600,true,ctrl,queue)==1 && !window.quiet);
    ctrl.pending=Control160::none;
    window.quiet=512;
    assert(window.pauseMs(52000,600,false,ctrl,queue)==1 && !window.quiet);
    window.quiet=512;
    ctrl.address=0;
    assert(window.pauseMs(53000,600,true,ctrl,queue)==1 && !window.quiet);
    ctrl.address=23;
    ctrl.config=1;
    window.observe(expires-1,ctrl.address,ctrl.config);
    assert(window.configured && window.limit==expires-1+2400000);
    window.quiet=512;
    ctrl.config=0;
    assert(window.pauseMs(expires+120,600,true,ctrl,queue)==1 && !window.quiet);
    assert(!window.approvalIdle(0x41,ctrl,queue));
}
int main(){
    prearmedSetup();
    hostApproval();
    for(unsigned variant=0;variant<=7;variant++){
        TestPort port;
        unsigned ring[1024]{};
        Trb162::Page page{};
        page.ctrl=variant==7?0u:1u;
        port.events=variant==6?4u:0u;
        auto done=restartStream243(0x41,0,variant==1,variant==2,port,[&](){return port.next();},
            [&](){return port.next();},ring,page,variant==3?0:6,
            variant==4?Command163::busy:Command163::ok,variant!=5);
        if(variant)assert(done==0x41 && !port.count);
        else assert(done==0 && !page.ctrl && port.count==10);
    }
    lateAttach();
    idleControl();
    ControlDeadline243 deadline;
    assert(deadline.limit==40000 && !deadline.canSleep(31999,10));
    assert(deadline.canSleep(32000,10) && !deadline.canSleep(33900,17));
    deadline.observe(39000,0,0);
    assert(!deadline.addressed && deadline.limit==40000);
    deadline.observe(39980,28,0);
    assert(deadline.canSleep(39981,0x41) && deadline.limit==79980);
    deadline.observe(43100,0,0);
    deadline.observe(43120,29,0);
    assert(deadline.limit==79980 && !deadline.configured);
    deadline.observe(45120,29,1);
    deadline.observe(47120,29,0);
    deadline.observe(47121,29,1);
    assert(deadline.limit==2445120 && deadline.configured && deadline.canSleep(50000,0x51));
    alignas(4096) volatile uint32_t ring[1024]{};
    Trb162::Page page{};
    // Before the first vendor IN/OUT: only an acknowledged queue.reset
    // following a real EP0 OUT may be recovered, never a descriptor error.
    for(unsigned event:{1u,0x101u,0x201u,0x40u,0x105u,0x80000101u})
    for(unsigned attempt=0;attempt<=2;++attempt)
    for(unsigned posted:{0u,6u})
    for(auto error:{Command163::ok,Command163::timeout,Command163::descriptor,Command163::reset})
    for(unsigned fault=0;fault<=10;++fault){
        TestPort port{0,fault};
        auto current=[&](){return port.next();};
        auto reset=[&](){assert(port.count==4);return port.next();};
        ring[0]=ring[1023]=0x1234;page.ctrl=0xc23;page.bytes[0]=0xaa;
        const bool allow=(event==1 || event==0x101 || event==0x80000101u) &&
                         attempt<2 && posted && error==Command163::reset;
        assert(!interruptedSetup243(13,event,0,attempt,posted,error));
        assert(!interruptedSetup243(14,event,1,attempt,posted,error));
        auto ret=restartStream243(14,event,0,attempt,port,current,reset,ring,page,posted,error);
        if(!allow)assert(ret==14 && !port.count);
        else if(fault)assert(ret==(fault<=3?0x71u:fault<=7?0x72u:0x73u) && port.count==fault);
        else assert(!ret && port.count==10);
        const bool cleared=allow && (!fault || fault>=8);
        assert(ring[0]==(cleared?0u:0x1234u) && ring[0]==ring[1023]);
        assert(page.ctrl==(cleared?0u:0xc23u) && page.bytes[0]==(cleared?0u:0xaau));
    }
    for(unsigned event:{0u,1u,0x101u,0x201u,0x40u,0x901u,0xb01u,0x103u}){
        for(unsigned stage:{10u,14u,12u,13u,0x63u,0x68u}){
            for(unsigned attempt=0;attempt<3;attempt++){
                for(unsigned fault=0;fault<=10;fault++){
                    TestPort port{0,fault};
                    auto current=[&](){return port.next();};
                    auto reset=[&](){assert(port.count==4);return port.next();};
                    for(auto &w:ring)w=~0u;
                    page.ctrl=0xc23;page.lo=4;page.hi=1;page.size=96;
                    for(auto &c:page.bytes)c=0xaa;
                    assert(restartStream243(stage,event,0,attempt,port,current,reset,ring,page)==stage && !port.count);
                    if(stage==10){
                        page.ctrl=0;
                        assert(restartStream243(stage,event,126,attempt,port,current,reset,ring,page)==stage && !port.count);
                        for(unsigned pending:{4u,~0u}){
                            port.events=pending;
                            assert(restartStream243(stage,event,0,attempt,port,current,reset,ring,page)==stage && !port.count);
                        }
                        port.events=0;
                    }
                    auto ret=restartStream243(stage,event,stage==10?0:126,attempt,port,current,reset,ring,page);
                    const bool allowed=stage==10 ? !event && !attempt :
                        stage==14 && (event==1 || event==0x101) && attempt<2;
                    if(!allowed)assert(ret==stage && !port.count);
                    else if(fault)assert(ret==(fault<=3?0x71u:fault<=7?0x72u:0x73u) && port.count==fault);
                    else assert(!ret && port.count==10);
                    bool cleared=allowed && (!fault || fault>=8);
                    for(auto &w:ring)assert(w==(cleared?0:~0u));
                    for(auto &c:page.bytes)assert(c==(cleared?0:0xaa));
                    assert(page.ctrl==(cleared || stage==10?0u:0xc23u) && page.size==(cleared?0u:96u));
                }
            }
        }
    }
}
