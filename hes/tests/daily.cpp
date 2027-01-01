// Host tests. No I/O to a handset, network or sound device.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "../package/HesDaily.h"
#include "../daily/HesBattery.h"
#include "../daily/HesDma.h"
#include "../daily/HesFs.h"
#include "../daily/HesJoin.h"
#include "../daily/HesPanel.h"
#include "QcomQshAls.h"

static void keys(){
    using namespace hes;
    assert(buttons(128,true,true)==2 && buttons(64,true,true)==8 && buttons(0,false,true)==4);
    assert(buttons(128,true,false)==0 && buttons(192,false,true)==14);
    auto key=[](unsigned raw,unsigned press,bool dark=false){
        DailyKeys k;
        k.sample(0,0,dark); k.sample(0,200,dark);
        Action action=None;
        unsigned count=0;
        for(unsigned i=0;i<press+60;i++){
            Action a=k.sample(i<press?raw:0,250+i,dark);
            if(a!=None){action=a;++count;}
        }
        if(action!=Louder && action!=Quieter)assert(count<=1);
        return action;
    };
    assert(key(2,36)==Blank && key(2,1200)==None && key(2,100,true)==Wake);
    assert(key(4,10)==None && key(4,100)==Louder && key(8,100)==Quieter);
    assert(key(4,540)==Louder && key(8,660)==Quieter && key(8,250,true)==Wake);
    for(unsigned code:{4u,8u}){
        DailyKeys held;
        held.sample(0,0,false);held.sample(0,200,false);
        unsigned repeats=0;
        for(unsigned ms=0;ms<6120;ms++){
            Action a=held.sample(ms<6000?code:0,ms+250,false);
            if(a==None)continue;
            assert(ms==475+repeats*140 && ms<6000 && a==(code==4?Louder:Quieter));
            ++repeats;
        }
        assert(repeats==40);
    }
    assert(key(12,320)==None && key(12,960)==None && key(14,920)==None);
    DailyKeys k;
    for(unsigned i=0;i<900;i++)assert(k.sample(i<700?2:0,i,false)==None);
    assert(k.armed);
    assert(k.sample(4,950,false)==None && k.sample(4,967,false)==None);
    assert(k.sample(12,999,false)==None && k.sample(12,1020,false)==None);
    assert(k.sample(12,1820,false)==None);
    assert(k.sample(8,1830,false)==None && k.sample(8,1850,false)==None);
    assert(k.sample(0,2000,false)==None && k.sample(0,2020,false)==None);
    DarkTouch w;
    assert(w.suppress(true,true) && w.suppress(true,false));
    assert(!w.suppress(false,false) && !w.suppress(true,false));
    Light l;
    assert(!l.automatic && !l.ambient(250));
    // The standalone controller can still be tested independently of the manual gate.
    l.act(Auto);
    assert(l.ambient(250) && l.dirty); l.confirmed();
    assert(!l.ambient(250) && !l.ambient(501) && !l.ambient(0));
    for(int i=0;i<25;i++)l.act(Dimmer);
    assert(l.level==0 && !l.automatic && !l.ambient(500) && l.target()==128);
    for(int i=0;i<25;i++)l.act(Brighter);
    assert(l.level==HesMaxLevel && l.target()==11200);
    l.confirmed(); l.act(Blank);assert(l.dark && l.target()==0 && l.dirty);
    l.act(Wake);assert(!l.dark && !l.dirty);
    l.act(Auto);l.act(Blank);l.confirmed();assert(!l.ambient(1));
    l.act(Wake);assert(l.dirty && l.target()==11200);l.confirmed();
    unsigned prev=0;
    for(unsigned v=1;v<=500;v++){
        l.ambient(v);assert(l.target()>=prev && l.target()<=8300 && l.target()>=400);
        l.confirmed();prev=l.target();
    }
    assert(fromNits(0)==0 && fromNits(~0u)==maxLight && !fineCommand(maxLight+1,0));
    prev=0;
    for(unsigned v=0;v<=maxLight;v++){
        assert(fromNits(lightNits(v))==v);
        unsigned cmd=fineCommand(v,3000);
        assert((cmd&fineTag) && (cmd&65535)==v && ((cmd>>16)&1023)==1000);
        l.manual(v);
        assert(l.target()>=prev && l.target()>=128 && l.target()<=11200);
        assert(!l.automatic && !l.ambient(200));
        if(!(v&255))assert(l.target()==dbvSteps[v/256]);
        prev=l.target();
    }
    for(unsigned a:dbvSteps)for(unsigned b:dbvSteps)for(unsigned ms:{72u,120u,360u,1000u}){
        LightRamp r{};
        r.reset(a,b,1000,ms);
        unsigned last=a;
        for(unsigned t=0;t<ms+24;t+=12){
            unsigned v=r.next(1000+t,last,b);
            assert(a<b?(v>=last && v<=b):(v<=last && v>=b));
            if(a!=b && !t)assert(v!=b);
            if((t%48)!=24)last=v; // a skipped DSI slot does not become the start of another fade
        }
        assert(r.next(1000+ms,last,b)==b);
    }
    LightRamp r{};
    r.reset(128,11200,1,120);
    unsigned start=r.next(13,128,11200);
    r.reset(start,128,16,120);
    assert(start>128 && r.next(16,start,128)<start);
    for(unsigned v:{0u,~0u,11200u}){
        r.reset(v,0,0,360);assert(r.next(0,v,0)==0);
        r.reset(0,4250,0,360);assert(r.next(0,0,4250)==4250);
    }
    // Captured DBV endpoints and long gaps on the 2nn5mn display bus.
    for(unsigned a:{0x717u,0x5e2u,0x6b7u,0x5cbu,400u,8300u})
    for(unsigned b:{0x717u,0x5e2u,0x6b7u,0x5cbu,400u,8300u}){
        if(a==b)continue;
        unsigned last=a;
        r.reset(a,b,1,0,true);
        assert(r.duration==(b>a?540u:840u));
        uint64_t now=1;
        for(unsigned i=0;i<350 && last!=b;i++){
            now+=(i==2?180:i==7?540:12);
            unsigned v=r.next(now,last,b);
            assert(a<b?(v>=last && v<=b):(v<=last && v>=b));
            unsigned delta=a<b?v-last:last-v;
            assert(delta<=LightRamp::ambientLimit(last,b>a));
            last=v;
        }
        assert(last==b);
    }
    r.reset(0x717,0x5e2,0,0,true);
    unsigned interrupted=r.next(400,0x717,0x5e2);
    r.reset(interrupted,0x717,400,0,true);
    assert(r.next(640,interrupted,0x717)>=interrupted);
    r.reset(interrupted,0,400,0,true);
    assert(!r.next(400,interrupted,0));
    Light fractional{};fractional.act(Auto);
    assert(fractional.ambientFixed((60u<<16)+32768) && fractional.position!=fromNits(60u<<16));
    assert(!fractional.ambientFixed(~0u));
    puts("HES auto brightness with interrupted, blocked and reversed ramps OK");
    puts("HES 4097 native brightness levels, 1156 ramps, interruption, dark and wake OK");
    uint32_t lux=0;
    assert(qsh_f32_bits_to_millilux(0x42c80000,&lux) && lux==100000);
    for(auto v:{0xff800000u,0x7fc00000u,0xbf800000u})assert(!qsh_f32_bits_to_millilux(v,&lux));
    ShengAlsController c{};
    sheng_als_ctrl_init(&c);
    int32_t target=0;
    assert(sheng_als_ctrl_sample(&c,100000,1,&target) && target>0);
    assert(!sheng_als_ctrl_sample(&c,100000,500,&target));
    sheng_als_ctrl_manual(&c,100<<16,550);
    assert(c.override_until_ms==3550 && !sheng_als_ctrl_sample(&c,3000,3549,&target));
    assert(sheng_als_ctrl_sample(&c,3000,3550,&target) && target>0 && target<(100<<16));
    c.display_active=0;
    assert(!sheng_als_ctrl_sample(&c,9000000,2000,&target));
    puts("HES keys, suppression, 500 light targets and QSH filtering OK");
}

static void power(){
    using namespace hes::battery;
    constexpr int values[]={4,1,10000,1,4489000,1300,0,10253100,10000000,9989000,-468,4727000,541000,1};
    constexpr unsigned ids[]={0,2,4,0,7,12,13,14,16,17,9,1,3,0};
    Sample s{};
    Packet p{};
    for(unsigned i=0;i<Fields;i++){
        assert(request(i,p) && p.owner==32778 && p.type==1 && p.op==((i==Usb || i>=UsbVoltage)?0x32u:0x30u));
        assert(!p.a && p.b==ids[i] && !p.c);
        p.a=p.b; p.b=values[i];
        unsigned char raw[32]={};
        memcpy(raw+1,&p,sizeof p);
        assert(!s.response(i,nullptr,sizeof p) && !s.response((i+1)%Fields,raw+1,sizeof p));
        for(unsigned len=0;len<31;len++)if(len!=sizeof p)assert(!s.response(i,raw+1,len));
        for(unsigned off:{0u,4u,8u,12u}){
            raw[1+off]^=1;
            assert(!s.response(i,raw+1,sizeof p));
            raw[1+off]^=1;
        }
        raw[21]=1; assert(s.response(i,raw+1,sizeof p) && !s.has(i));
        raw[21]=0; assert(s.response(i,raw+1,sizeof p) && s.has(i));
        assert(s.ready()==(i==UsbEnd));
    }
    assert(!request(Fields,p) && !request(0xffffffffu,p));
    assert(s.full() && !s.charging() && s.percent()==100 && s.mah(Design)==10000 && s.mah(Full)==9989);
    assert(s.stableUsb() && s.remainingMah()==-1 && s.value[Current]==-468);
    assert((s.powerFlags(false)&7)==7 && !valid(Current,INT32_MIN));
    assert(!valid(UsbVoltage,3000000) && !valid(UsbCurrent,-1) && valid(UsbCurrent,0));
    Refresh refresh{};
    s.mask&=~(1u<<UsbEnd);
    assert(!s.ready() && !s.stableUsb() && !refresh.publish(s,0,false));
    assert(refresh.pauseMs(s,false)==400 && refresh.pauseMs(s,true)==400 && refresh.pauseMs(s,true)==3000);
    s.mask|=1u<<UsbEnd;
    assert(s.ready() && refresh.pauseMs(s,false)==10000);
    s.value[Counter]=9443000;
    assert(s.remainingMah()==9443);
    s.value[Status]=1; assert(s.charging() && !s.full());
    s.value[Usb]=0;assert(!s.ready() && !s.charging());
    assert(!s.stableUsb() && s.remainingMah()==-1 && !(s.powerFlags(false)&7));
    s.value[UsbEnd]=0;
    s.value[Status]=2; assert(s.ready());
    s.value[Present]=0;assert(!s.ready());
    assert(valid(Cycles,0) && valid(Temp,-3500) && !valid(Capacity,-1) && !valid(Capacity,10001));
    assert(!valid(Usb,2) && !valid(Voltage,4489) && !valid(Status,0) && !valid(Full,0));
    for(int v=0;v<=10000;v++){s.value[Capacity]=v;assert(s.percent()==unsigned((v+50)/100));}
    for(unsigned i=0;i<Fields;i++)assert(query(i,p)==24);
    assert(query(Gauge,p)==20 && p.owner==0x800e && p.type==1 && p.op==0x10000 && p.a==7 && p.b==48);
    assert(query(FgState,p)==20 && p.owner==0x800e && p.type==1 && p.op==0x10000 && p.a==24 && p.b==4);
    assert(query(CcValue,p)==20 && p.owner==0x800e && p.type==1 && p.op==0x10000 && p.a==41 && p.b==4);
    assert(!query(Queries,p) && !query(~0u,p));
    // Unaligned fixed-size reply with the observed Android HES main gauge
    // values and a deliberately divergent 50% secondary source.
    uint8_t buf[534]={};
    auto put=[&](unsigned off,uint32_t v){memcpy(buf+1+off,&v,4);};
    put(0,0x800e);put(4,1);put(8,0x10000);put(12,7);put(528,48);
    put(16,1);put(20,10000);put(36,9989);put(48,9443);
    put(56,425496);put(60,4000); // neither tail word is FC or RM on HES
    s.value[Present]=1;s.value[Capacity]=5000;
    assert(s.ready() && s.percent()==50);
    const LinkUp hello{};
    assert(hello.owner==0x800e && hello.op==0x10002 && hello.event==0x51 && hello.type==1);
    for(auto x:hello.data)assert(!x);
    s.value[Design]=4000000;s.value[Full]=4000000;
    assert(!s.ready() && s.mah(Design)==10000);
    s.value[Design]=10000000;
    assert(!s.ready());
    for(unsigned n=0;n<532;n++)assert(!s.response(Gauge,buf+1,n));
    assert(!s.response(Gauge,buf+1,533) && !s.response(Gauge,nullptr,532));
    for(unsigned off:{0u,4u,8u,12u}){
        buf[off+1]^=1;
        assert(!s.response(Gauge,buf+1,532));
        buf[off+1]^=1;
    }
    for(unsigned off:{16u,20u,36u,48u,528u}){
        buf[off+4]^=0x80;
        assert(s.response(Gauge,buf+1,532) && !s.gaugeFull && s.percent()==50);
        buf[off+4]^=0x80;
    }
    assert(s.response(Gauge,buf+1,532) && s.ready() && s.percent()==100 && s.mah(Counter)==9443 && s.mah(Full)==9989);
    s.mask&=~(1u<<Capacity);
    assert(s.ready());
    for(unsigned v=0;v<=10000;v++){
        put(20,v);
        assert(s.response(Gauge,buf+1,532) && s.percent()==v/100);
    }
    s={};
    put(48,9990);
    assert(s.response(Gauge,buf+1,532) && !s.gaugeFull && !s.ready());
    // Exact 12-word OEM response from the .117 HES-W00 on SW27k6.
    unsigned observed[]={1,5000,0,250,5,4000,4000000,470,2000,0,425496,4000};
    for(unsigned i=0;i<12;i++)put(16+i*4,observed[i]);
    assert(s.response(Gauge,buf+1,532) && !s.gaugeFull && !s.ready());
    assert(s.rawSoc==5000 && s.rawFull==4000 && s.rawCounter==2000);
    put(44,uint32_t(-167));put(36,10000);put(48,5000);
    assert(s.response(Gauge,buf+1,532) && s.gaugeFull==10000 && s.percent()==50);
    assert(s.gaugeWords[1]==5000 && s.gaugeWords[7]==-167 && s.gaugeWords[10]==425496);
    put(36,4000);put(48,2000);put(56,5000);put(60,10000);
    assert(s.response(Gauge,buf+1,532) && !s.gaugeFull);
    put(528,4);
    assert(s.response(Gauge,buf+1,532) && !s.gaugeFull && !s.gaugeWords[1]);
    assert(!s.response(FgState,buf+1,532));
    put(12,24);put(16,uint32_t(-2));
    for(unsigned n=0;n<532;++n)assert(!s.response(FgState,buf+1,n));
    assert(!s.response(FgState,buf+1,533) && !s.response(Gauge,buf+1,532));
    assert(s.response(FgState,buf+1,532) && s.haveState && s.fgState==-2 && !s.ready());
    put(528,48);
    assert(s.response(FgState,buf+1,532) && !s.haveState && !s.fgState);
    assert(!s.response(CcValue,buf+1,532));
    put(12,41);
    assert(s.response(CcValue,buf+1,532) && !s.haveCc && !s.ccValue);
    put(528,4);
    assert(!s.response(FgState,buf+1,532) && !s.response(Gauge,buf+1,532));
    for(unsigned n=0;n<532;++n)assert(!s.response(CcValue,buf+1,n));
    assert(!s.response(CcValue,buf+1,533) && s.response(CcValue,buf+1,532));
    assert(s.haveCc && s.ccValue==-2 && !s.ready() && !s.haveState);
    puts("HES BATTMGR and Honor GET 7/24/41, .117 FC/RM, unaligned replies, fallback and 10001 levels OK");
}

static void bindings(){
    using namespace hes;
    Range r[]={audioSensors,{wlan.base,0x4000000},{wlan.base+0x4000000,0x4000000}};
    unsigned char b[sizeof r+1];
    memcpy(b+1,r,sizeof r);
    assert(covered(wlan,b+1,sizeof r) && covered(audioSensors,b+1,sizeof r));
    assert(!separate(wlan,b+1,sizeof r) && separate(wlan,r,sizeof(Range)));
    assert(!covered(wlan,r,sizeof r-1) && !separate(wlan,r,sizeof r-1));
    assert(!covered(wlan,nullptr,0) && !separate(audioSensors,nullptr,0));
    r[1].bytes-=4096;assert(!covered(wlan,r,sizeof r));
    r[1]={~0ull-4095,4096};
    assert(!covered(wlan,r,sizeof r) && !separate(audioSensors,r,sizeof r));
    Network n{};
    struct {unsigned ssid_len;unsigned char ssid[32];unsigned caps;} bss{3,{'a','b','c'},16};
    assert(!n.valid());memcpy(n.magic,"HES1",4);
    memcpy(n.ssid,bss.ssid,3);n.length=3;memset(n.key,'f',64);
    assert(n.valid() && n.matches(bss));
    bss.caps=0;assert(!n.matches(bss));bss.caps=16;
    bss.ssid[2]='b';assert(!n.matches(bss));
    n.key[63]='g';assert(!n.valid());n.key[63]='0';
    n.length=33;assert(!n.valid());n.length=2;assert(!n.valid());
    n.clear();for(auto c:n.key)assert(!c);for(auto c:n.ssid)assert(!c);
    puts("HES DMA coverage, Wi-Fi profile rejection and zeroization OK");
}
struct Bus {
    uint16_t reg[2][256]{};
    unsigned calls=0,fail=0,resetCount=0,delayMs=0;
    Bus(){
        for(auto &r:reg){r[3]=0x5500;r[5]=15;r[8]=0x42;r[0x4c]=0x4000;}
    }
    void delay(unsigned ms){delayMs+=ms;}
    void reset(bool on){assert(!on);++resetCount;}
    bool read(uint8_t chip,uint8_t addr,uint16_t &val){
        assert(chip==0x50 || chip==0x51);
        if(++calls==fail)return false;
        val=reg[chip&1][addr];return true;
    }
    bool write(uint8_t chip,uint8_t addr,uint16_t val){
        assert(chip==0x50 || chip==0x51);
        if(++calls==fail)return false;
        if(addr==0x16)assert(val==fs19::volume);
        reg[chip&1][addr]=val;return true;
    }
};
static void audio(){
    Bus bus;
    fs19::Pair<Bus> pair{bus};
    assert(!pair.start() && !pair.check() && pair.stop());
    assert(pair.init() && pair.present && !pair.playing);
    for(auto &r:bus.reg)assert(r[0x10]==1 && r[0x11]==0x22 && r[0x16]==fs19::volume);
    uint32_t pin=0;
    for(unsigned n=0;n<65536;n++){
        bool legal=((n>>2)&15)<=1;
        assert(fs19::configureWire(n,pin)==legal);
        if(legal){
            assert((pin&fs19::wireMask)==0x2007);
            assert((pin&~fs19::wireMask)==(n&~fs19::wireMask));
        }
    }
    assert(!fs19::configureWire(~0u,pin));
    assert(pair.start() && pair.playing && pair.check() && pair.stop());
    assert(!pair.playing && pair.present && !bus.resetCount);
    unsigned n=bus.calls;
    for(unsigned i=1;i<=n;i++){
        Bus fail; fail.fail=i;
        fs19::Pair<Bus> p{fail};
        assert(!(p.init() && p.start() && p.check() && p.stop()));
        assert(!p.playing && !p.present && fail.resetCount && fail.delayMs<100);
    }
    for(unsigned chip=0;chip<2;chip++){
        Bus id; id.reg[chip][3]=0x5400;
        fs19::Pair<Bus> wrong{id};
        assert(!wrong.init() && !wrong.present && id.resetCount==1 && id.calls<=2);
        for(int r:{5,8,0xab,0x4c,6}){
            Bus fault;
            fs19::Pair<Bus> p{fault};
            assert(p.init() && p.start());
            fault.reg[chip][r]=(r==0xab||r==6)?2:0;
            assert(!(p.check() && p.stop()) && fault.resetCount && !p.present && !p.playing);
        }
    }
    fs19::Filter f{};
    for(unsigned i=0;i<80000;i++){
        int s=f.run(i&1?-32768:32767,i%2);
        assert(s>=-8191 && s<=8191);if(i>4000)assert(s==0);
    }
    for(unsigned i=0;i<80000;i++){
        int s=f.run(i&2?-32768:32767,i%2);assert(s>=-8191 && s<=8191);
    }
    printf("HES FS19v4 stereo start, stop, %u bus failures, 2 IDs, 10 faults and 160000 samples OK\n",n);
}
int main(){keys();power();bindings();audio();}
