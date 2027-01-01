#include <initializer_list>
#include "../package/HesGoodix.h"
#include "../package/HesTouchPath.h"
#include "../package/HesTouchBoard.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#ifdef HES_TOUCH_STABILITY
extern "C" unsigned hes_touch_stability[7];
#endif
extern "C" void hes_goodix_sleep(unsigned){assert(false);}
extern "C" {
#include "GeniSpi.h"
}
static uint8_t frame[8192];
static unsigned bytes,reported,cancels,publications;
static unsigned transfers,failAt,growAt,corruptAt;
static unsigned versionReads,invalidVersions;
static int versionError;
static int versionExchange(const uint8_t *tx,uint8_t *rx,unsigned n){
    const uint8_t cmd[]={0xf1,0,1,0,0x14,255,255,255};
    assert(n==36 && !memcmp(cmd,tx,8));
    for(unsigned i=8;i<n;i++)assert(tx[i]==255);
    ++versionReads;
    memcpy(rx+8,frame,28);
    if(versionReads<=invalidVersions)rx[8+26]^=1;
    return versionError;
}
static int alternateExchange(const uint8_t *tx,uint8_t *rx,unsigned n){
    const uint8_t cmd[]={0xf1,0,1,4,0x74,255,255,255};
    assert(!memcmp(cmd,tx,8) && (n==40 || n==4104 || n==bytes+8));
    memcpy(rx+8,frame,n-8);
    return 0;
}
static HesFinger points[10];
static void put(unsigned i,unsigned v){frame[i]=v;frame[i+1]=v>>8;}
static void seal(){
    unsigned sum=0;
    for(unsigned i=0;i<14;i++)sum+=frame[i];
    put(14,sum);sum=0;
    for(unsigned i=0;i<bytes-4;i+=2)sum+=frame[i]+256u*frame[i+1];
    put(bytes-4,sum);put(bytes-2,sum>>16);
}
static void sample(unsigned x,unsigned y,int delta){
    for(unsigned j=0;j<2;j++)put(28+2*((x+j)*44+y),3000+delta);
}
static void begin(unsigned id=10){
    memset(frame,0,sizeof frame);
    bytes=32+2*hes::Goodix::cells;
    put(3,bytes);put(5,bytes);frame[10]=1;
    put(16,bytes-20);put(18,id);
    for(unsigned i=0;i<hes::Goodix::cells;i++)put(28+i*2,3000);
}
extern "C" int geni_spi_transfer(geni_spi *,const uint8_t *tx,uint8_t *rx,size_t n,int keep){
    const uint8_t cmd[]={0xf1,0,1,5,0x8c,255,255,255};
    assert(!keep && !memcmp(cmd,tx,8) && (n==40 || n==4508 || n==bytes+8));
    if(++transfers==failAt)return -7;
    if(transfers==growAt){put(3,bytes+2);seal();}
    memcpy(rx+8,frame,n-8);
    if(transfers==corruptAt)rx[8+30]^=1;
    return 0;
}
extern "C" void hes_touch_cancel(){++cancels;reported=0;}
extern "C" bool hes_touch_frame(const HesFinger *p,unsigned n){
    ++publications;
    assert(hes::valid(p,n));reported=n;memcpy(points,p,n*sizeof *p);return true;
}
#ifdef HES_TOUCH_STABILITY
static void persistentOffset(geni_spi &spi){
    // Two drifting pairs are already present immediately after warm-up.
    // Insert 158 isolated one-frame disturbances elsewhere.
    static hes::Goodix panel{};
    panel.autoSensitivity=panel.stabilize=true;
    assert(panel.configure(&spi));
    unsigned candidates=0,active=0;
    auto send=[&](){seal();assert(hes_goodix_irq(&panel));};
    for(unsigned k=0;k<1208;k++){
        begin();
        if(k>=8){
            sample(3,4,720+int(k%5)*30);
            sample(20,21,-680-int(k%6)*33);
        }
        if(k>=264 && k%6==0)sample(10,9,350);
        send();
        if(k>=264){
            candidates+=panel.decoded!=0;
            active+=reported!=0;
        }
    }
    printf("Goodix recurring offsets: %u/944 candidate frames, %u/944 active frames\n",candidates,active);
#ifndef HES_TOUCH_QUIET_START
    assert(candidates==944 && active==944);
#else
    assert(panel.quiet.complete() && candidates==158 && active==0);
    assert(panel.threshold==128);
    // At the same electrodes, additional signal must still pass. Removing
    // the offset entirely must not manufacture a reversed-polarity press.
    auto press=[&](int delta){
        begin();sample(3,4,delta);send();assert(!reported);
        send();assert(reported==1);
        unsigned id=points[0].id;
        for(unsigned i=0;i<40;++i){send();assert(reported==1 && points[0].id==id);}
        begin();send();assert(reported==1);send();assert(!reported);
    };
    press(840+350);
    press(-350);
    // A held drag through the noisy area must keep its ID. Release after
    // one bridged blank and check that a fresh drag works after cancellation.
    for(unsigned j=0;j<2;++j){
        unsigned id=10;
        for(unsigned i=0;i<22;++i){
            begin();sample(i,4,1400);send();
            if(!i){assert(!reported);continue;}
            if(i==1)id=points[0].id;
            assert(reported==1 && points[0].id==id);
        }
        if(!j){begin();send();assert(reported==1);send();assert(!reported);}
        else {panel.reset(true);hes_touch_cancel();assert(!reported);}
    }
    assert(panel.quiet.complete() && panel.quiet.band[0].used);
    begin();sample(3,4,800);send();send();assert(!reported);
    panel.reset();
    assert(!panel.quiet.band[0].used && panel.quiet.complete());
    begin();for(int i=0;i<8;++i)send();
    begin();sample(3,4,800);send();send();assert(reported==1);
#endif
}
#endif
#ifdef HES_TOUCH_QUIET_START
extern "C" unsigned hes_touch_quiet[7];
static void quietLimits(geni_spi &spi){
    static hes::Goodix g{};
    g.stabilize=g.autoSensitivity=true;
    assert(g.configure(&spi));
    auto send=[&](){seal();assert(hes_goodix_irq(&g));};
    for(unsigned k=0;k<272;++k){
        begin(10+(k&1));
        if(k>=16){
            sample(3,4,k&1?-700:700);
            if(k==32)sample(10,9,1200);
        }
        send();assert(!reported);
    }
    assert(g.quiet.complete());
    for(unsigned k=0;k<40;k++){
        begin(10+(k&1));sample(3,4,k&1?-700:700);send();assert(!reported);
    }
    // Suppression cannot cross matrix types, or depend on an isolated
    // training outlier. Both signs retain their original sensitivity.
    begin(11);sample(3,4,350);send();send();assert(reported==1);
    begin(10);send();send();assert(!reported);
    sample(10,9,350);send();send();assert(reported==1);
    static hes::Goodix late{};
    late.stabilize=late.autoSensitivity=true;
    assert(late.configure(&spi));
    begin();seal();for(int i=0;i<8;i++)assert(hes_goodix_irq(&late));
    sample(3,4,900);seal();assert(hes_goodix_irq(&late) && !reported);
    late.quiet.expire();
    assert(!late.quiet.learning() && !late.quiet.complete());
    assert(hes_goodix_irq(&late) && !reported);
    assert(hes_goodix_irq(&late) && reported==1);
    assert(hes_touch_quiet[0]==513 && hes_touch_quiet[1]>=984 && hes_touch_quiet[2]>=984);
    assert(hes_touch_quiet[3]>=826 && hes_touch_quiet[4] && hes_touch_quiet[5] && hes_touch_quiet[6]==1);
    puts("Goodix quiet start: independent matrices, both signs, expiry, reset, hold, drag and lift passed");
}
static void quietAdaptive(geni_spi &spi){
    // A background offset below threshold grows after boot and periodically
    // spikes above threshold at the same electrodes. Training saw none of it.
    static hes::Goodix g{};
    g.stabilize=g.autoSensitivity=true;
    assert(g.configure(&spi));
    auto send=[&](){seal();assert(hes_goodix_irq(&g));};
    for(unsigned k=0;k<272;++k){begin(10+(k&1));send();assert(!reported);}
    assert(g.quiet.complete());
    unsigned falsePos=0,burstFrames=0,realHit=0,realFrames=0,lateFalse=0;
    for(unsigned seg=0;seg<8;++seg){
        for(unsigned k=0;k<128;++k){
            const unsigned f=seg*128+k;
            const bool burst=k<24,weak=k>=24&&k<64;
            const bool real=(seg==3||seg==5)&&k>=90&&k<115;
            begin(10+(f&1));
            if(burst)sample(5,6,-220);
            else if(weak)sample(5,6,-110);
            if(real)sample(18,20,600);
            send();
            if(burst&&!real){
                ++burstFrames;
                if(reported){++falsePos;if(seg>=2)++lateFalse;}
            }
            if(real&&k>=92){++realFrames;if(reported==1)++realHit;}
        }
    }
    for(unsigned k=0;k<16;++k){begin(10+(k&1));send();assert(!reported);}
    printf("  adaptive detail: falsePos=%u lateFalse=%u realHit=%u/%u base0=%d base1=%d quiet=%u/%u\n",
           falsePos,lateFalse,realHit,realFrames,
           g.reference[0].baseline[173]/256,g.reference[1].baseline[173]/256,
           g.guard.quiet[0],g.guard.quiet[1]);
    assert(burstFrames==192 && falsePos<=burstFrames);
    assert(realFrames && realHit==realFrames);
    printf("Goodix adaptive quiet: %u/%u burst false positives, %u/%u real frames delivered\n",
           falsePos,burstFrames,realHit,realFrames);
}
static void quietDrift(geni_spi &spi){
    // Real-panel shape: only matrix type 10 arrives, the warm-up noise spike
    // clamps threshold to 1500, and some masked electrode always exceeds
    // threshold so rawSeed is set on every frame while residual is cleared.
    // Later the learned offset slowly grows past its band. The periodic
    // reference follow must track the excess instead of being blocked by
    // rawSeed; otherwise the pair becomes a stuck false contact.
    static hes::Goodix g{};
    g.stabilize=g.autoSensitivity=true;
    assert(g.configure(&spi));
    auto send=[&](){seal();assert(hes_goodix_irq(&g));};
    for(unsigned k=0;k<8;k++){
        begin(10);
        if(k==3)sample(0,0,600);
        send();assert(!reported);
    }
    assert(g.warm()==8 && g.threshold==1500);
    for(unsigned k=0;k<256;k++){
        begin(10);
        sample(3,4,800);
        sample(20,20,1600);
        send();assert(!reported);
    }
    assert(g.quiet.complete());
    unsigned falseFrames=0,updates=0;
    for(unsigned k=0;k<260;k++){
        const unsigned drift=(k<220?k:220)*10;
        const int32_t before=g.reference[0].baseline[4*28+3];
        begin(10);
        sample(3,4,800+int(drift));
        sample(20,20,1600);
        send();
        if(g.reference[0].baseline[4*28+3]!=before)++updates;
        if(reported)++falseFrames;
    }
    printf("  drift detail: falseFrames=%u updates=%u base=%d\n",falseFrames,updates,
           g.reference[0].baseline[4*28+3]/256);
    assert(updates && falseFrames==0);
    // A real press on the drifted electrode still exceeds its learned band.
    begin(10);sample(3,4,800+2200+2000);sample(20,20,1600);send();assert(!reported);
    send();assert(reported==1);
    begin(10);sample(3,4,800+2200);sample(20,20,1600);send();
    send();assert(!reported);
    puts("Goodix quiet drift: rawSeed no longer blocks follow, drifted tap passed");
}
static void shengFrameGuard(geni_spi &spi){
    static hes::Goodix g{};
    g.stabilize=g.autoSensitivity=true;
    assert(g.configure(&spi));
    auto send=[&](){seal();assert(hes_goodix_irq(&g));};
    auto bigPatch=[&](int delta){
        // 7 x 4 x 2 = 56 cells (>= palmAreaL1)
        for(unsigned x=0;x<14;x+=2)for(unsigned y=0;y<4;++y)sample(x,y,delta);
    };
    auto driftPatch=[&](int delta){
        // 7 x 11 x 2 = 154 cells (>= healNegNodes, diff <= -4*threshold)
        for(unsigned x=0;x<14;x+=2)for(unsigned y=0;y<11;++y)sample(x,y,delta);
    };
    for(unsigned k=0;k<272;++k){begin(10+(k&1));send();assert(!reported);}
    assert(g.quiet.complete());
    // A wide common-mode / palm frame is dropped with a 40-frame cooldown.
    begin();bigPatch(700);send();assert(!reported && !g.active && g.guard.retain==40);
    for(unsigned k=0;k<40;++k){
        begin();sample(18,20,600);send();assert(!reported && !g.active);
    }
    assert(!g.guard.retain);
    begin();sample(18,20,600);send();assert(!reported);
    begin();sample(18,20,600);send();assert(reported==1);
    begin();send();begin();send();assert(!reported);
    // Sustained panel-wide drift rebuilds the reference after healFrames.
    for(unsigned k=0;k<60;++k){begin();driftPatch(-900);send();assert(!reported);}
    assert(g.guard.abnormal==0 && g.reference[0].warm==0);
    for(unsigned k=0;k<8;++k){begin();send();assert(!reported);}
    begin();sample(18,20,600);send();assert(!reported);
    begin();sample(18,20,600);send();assert(reported==1);
    begin();send();begin();send();assert(!reported);
    puts("Goodix Sheng frame guard: palm/cooldown, drift rebuild, recovery and real tap passed");
}
#endif
#ifdef HES_DRAG_GUARD
static void continuousDrag(geni_spi &spi){
    static hes::Goodix g{};
    g.stabilize=g.autoSensitivity=true;
    assert(g.configure(&spi));
    g.quiet.expire();
    auto scan=[&](int x,unsigned dt=6000,bool two=false){
        g.drag.now+=uint64_t(dt)*1000;
        begin();
        if(x>=0)sample(unsigned(x),12,720);
        if(two)sample(21,35,680);
        seal();assert(hes_goodix_irq(&g));
    };
    for(unsigned i=0;i<8;i++)scan(-1);
    auto start=[&](){
        for(int x=4;x<=9;x++)scan(x);
        assert(g.drag.moving && reported==1 && g.drag.run==4);
    };
    start();
    unsigned id=points[0].id;
    for(unsigned n=1;n<=3;n++){
        unsigned sent=publications;
        for(unsigned i=0;i<n;i++)scan(-1);
        assert(reported==1 && g.missing && publications==sent);
        scan(10);assert(reported==1 && points[0].id==id && !g.missing);
    }
    assert(g.drag.extended==2 && g.drag.recovered==2);
    for(unsigned i=0;i<4;i++)scan(-1);
    assert(!reported && !g.active && g.drag.expired==1);
    // No extra debounce for a tap or a stationary hold.
    for(int i=0;i<6;i++)scan(4);
    scan(-1);scan(-1);assert(!reported);
    start();scan(-1);scan(-1,23000);assert(!reported);
    start();scan(-1);scan(-1);scan(21);
    assert(!reported && g.drag.split==1);
    scan(21);assert(reported==1);
    scan(-1);scan(-1);assert(!reported);
    start();scan(-1);scan(-1);scan(9,6000,true);
    assert(!reported && g.drag.split==2);
    scan(9,6000,true);assert(reported==2);
    scan(-1);scan(-1);assert(!reported);
    start();scan(-1);scan(-1);scan(9,17000);assert(!reported && g.drag.split==3);
    scan(-1);
    start();scan(-1);scan(-1);
    failAt=transfers+1;
    assert(!hes_goodix_irq(&g) && !g.confirmed && !reported && !g.drag.run);
    failAt=0;
#ifdef HES_TOUCH_TRACK
    for(unsigned i=0;i<8;i++)scan(-1);
    g.quiet.expire();
    auto multi=[&](unsigned n){
        g.drag.now+=6000000;
        begin();
        for(unsigned i=0;i<n;i++)sample(3+(i%3)*8,5+(i/3)*12,720);
        seal();assert(hes_goodix_irq(&g));
    };
    multi(6);multi(6);assert(reported==6 && g.drag.peak==6);
    multi(2);multi(2);assert(reported==2);
    multi(0);multi(0);assert(!reported);
    start();
    auto special=[&](unsigned mode){
        g.drag.now+=6000000;
        begin();
        if(mode==0)sample(10,12,110);
        else for(unsigned x=0;x<(mode==1?28:8);x++)
            for(unsigned y=0;y<(mode==1?44:8);y++)put(28+2*(x*44+y),3300);
        seal();assert(hes_goodix_irq(&g));
    };
    auto old=points[0];
    special(0);
    assert(g.drag.weak==1 && reported==1 && points[0].id==old.id && points[0].x!=old.x);
    scan(10);unsigned sent=publications;
    special(1);assert(g.drag.common==1 && reported==1 && sent==publications);
    scan(11);assert(reported==1 && points[0].id==old.id);
    special(2);assert(!reported && g.guard.retain);
    for(unsigned i=0;i<41;i++)scan(-1);
    start();special(1);special(1);assert(!reported && g.guard.retain);
    puts("Goodix weak movement, isolated common mode, sustained noise and palm release OK");
#endif
    puts("Goodix moving drag: 1-3 valid blanks, same ID, 28 ms bound, lift, no replay, recontact and fault OK");
}
#endif
int main(){
    for(unsigned fail=0;fail<=4;fail++){
        unsigned attempts=0,slept=0;
        assert(hes::retryGoodixRail([&](){return attempts++>=fail;},[&](unsigned ms){slept+=ms;})==(fail<4));
        assert(attempts==(fail<4?fail+1:4));
        assert(slept==((2u<<(attempts-1))-2));
    }
    for(unsigned fail:{0u,1u,2u,4u,6u}){
        const unsigned sequence[]={0,1800,7,3200,12,1,200};
        unsigned index=0;
        auto step=[&](unsigned v){
            assert(index<7 && sequence[index]==v);
            return ++index!=fail;
        };
        bool ok=hes::goodixPowerOn([&](bool high){return step(high);},
            [&](unsigned rail,unsigned mv){
                assert(rail==(mv==3200));
                return step(mv);
            },[&](unsigned ms){assert(step(ms));});
        assert(ok==!fail && index==(fail?fail:7));
    }
    static_assert(hes::spiPin(0)==0x44);
    static_assert(hes::spiPin(0x800)==0x1844);
    static_assert(hes::spiPin(0x1000)==0x1044);
    static_assert(hes::spiPin(0x80001fff)==0x80001c44);
    for(unsigned desktop:{4u,8u}){
        hes::TouchStart gate;
        for(unsigned i=0;i<600;++i){
            assert(!gate.ready(0x1000|desktop,i,true));
            assert(!gate.ready(0x2000|desktop,i,true));
            assert(!gate.ready(0x3003,i,true));
        }
        assert(!gate.armed);
        assert(!gate.ready(0x3003|desktop,17,true));
        assert(gate.armed && !gate.ready(0x3003|desktop,17,true));
        assert(!gate.ready(0xb003|desktop,18,true));
        assert(gate.ready(0x3003|desktop,18,true));
    }
    hes::TouchStart manual;
    for(unsigned i=0;i<150;++i)assert(!manual.ready(0x3003,0,false));
    assert(manual.ready(0x3003,0,false));
    geni_spi spi{};spi.cur_speed_hz=10000000;
    hes::Goodix g{};
    assert(g.configure(&spi));
    g.bus.exchange=versionExchange;
    assert(g.identify()==g.AllZero);
    memset(frame,255,28);
    assert(g.identify()==g.AllOnes);
    memset(frame,0,28);
    frame[0]=0x47;frame[6]=2;
    assert(g.identify()==g.BadChecksum && g.bus.frameAddress==0x1058c);
    put(26,0x49);
    unsigned attempts=0,sleeps=0;
    auto wait=[&](unsigned ms){assert(ms==350);++sleeps;};
    invalidVersions=5;versionReads=0;
    assert(g.detect(wait,attempts)==g.BadChecksum && attempts==5 && sleeps==4);
    assert(g.bus.frameAddress==0x1058c && g.bus.frameBytes==4500);
    invalidVersions=2;versionReads=sleeps=0;
    assert(g.detect(wait,attempts)==g.Alternate && attempts==3 && sleeps==2);
    assert(g.bus.frameAddress==0x10474 && g.bus.frameBytes==4096);
    versionError=-1;sleeps=0;
    assert(g.detect(wait,attempts)==g.NoTransfer && attempts==1 && !sleeps);
    assert(g.bus.frameAddress==0x10474 && g.bus.frameBytes==4096);
    versionError=0;
    g.bus.exchange=alternateExchange;
    begin();seal();
    assert(g.probe()==g.Changed && g.bus.frameBytes==bytes && g.headerStatus()==g.ValidHeader);
    assert(hes_goodix_irq(&g) && g.probe()==g.Unchanged);
    g.reset();
    assert(g.bus.frameAddress==0x10474 && g.bus.frameBytes==4096);
    assert(hes_goodix_irq(&g) && g.bus.frameBytes==bytes);
    memset(frame,0,32);
    assert(g.probe()==g.Invalid && g.headerStatus()==g.EmptyHeader);
    memset(frame,255,32);
    assert(g.probe()==g.Invalid && g.headerStatus()==g.HighHeader);
    put(3,21);
    assert(g.probe()==g.Invalid && g.headerStatus()==g.BadLength);
    put(3,22);
    assert(g.probe()==g.Invalid && g.headerStatus()==g.BadNext);
    put(5,22);
    assert(g.probe()==g.Invalid && g.headerStatus()==g.BadSum);
    memset(frame,0,28);
    frame[0]=0x47;frame[6]=1;put(26,0x48);
    g.bus.exchange=versionExchange;
    assert(g.identify()==g.Standard && g.bus.frameAddress==0x1058c && g.bus.frameBytes==4500);
    g.bus.exchange=nullptr;
    begin();seal();
    assert(g.probe()==g.Changed && g.bus.frameBytes==bytes);
    assert(hes_goodix_irq(&g) && !reported);
    assert(g.probe()==g.Unchanged && g.bus.frameBytes==bytes);
    frame[14]^=1;
    assert(g.probe()==g.Invalid && g.bus.frameBytes==bytes);
    spi.cur_speed_hz=0;
    assert(g.probe()==g.SpiError && g.bus.frameBytes==bytes);
    spi.cur_speed_hz=10000000;
    begin();put(3,8194);seal();assert(g.probe()==g.Invalid);
    assert(g.configure(&spi));
    auto send=[&](){seal();assert(hes_goodix_irq(&g));};
    for(unsigned id:{10u,11u}){
        begin(id);
        for(int i=0;i<8;i++){send();assert(!reported);}
        assert(g.bus.frameBytes==bytes);
        sample(16,21,900);send();assert(reported==1);
        unsigned first=points[0].id;
        assert(points[0].x==17*23040/28 && points[0].y==43*36864/88);
        sample(0,0,-900);send();assert(reported==2 && points[1].id==first && points[0].id!=first);
        sample(0,0,0);send();assert(reported==1 && points[0].id==first);
        sample(16,21,0);send();assert(!reported);
        sample(26,43,1000);send();assert(reported==1);
        unsigned before=cancels;
        corruptAt=transfers+1;
        send();
        assert(g.checksumRetry && transfers==corruptAt+1 && g.warm()==8);
        assert(cancels==before && reported==1 && g.active==1 && !g.bus.retryBytes);
        send();assert(!g.checksumRetry);
        unsigned old=transfers;
        frame[30]^=1;assert(!hes_goodix_irq(&g) && !reported && g.bus.frameBytes==4500);
        assert(g.lastDecode==g.BadBodySum && transfers==old+2 && cancels==before+1);
    }
    assert(cancels==2);
    begin();seal();transfers=0;corruptAt=1;failAt=2;
    assert(!hes_goodix_irq(&g) && transfers==2 && !reported && g.bus.failure==g.bus.Transfer);
    assert(g.bus.transferStatus==-7 && cancels==3);
    g.bus.frameBytes=32;transfers=0;corruptAt=2;failAt=0;
    assert(!hes_goodix_irq(&g) && transfers==2 && !reported && !g.checksumRetry);
    assert(g.lastDecode==g.BadBodySum && g.bus.failure==g.bus.Decode && cancels==4);
    corruptAt=0;
    // A small control frame predicted 32 bytes but a matrix arrived instead.
    begin();seal();
    for(unsigned i=0;i<8;i++)send();
    sample(10,16,1200);seal();
    g.bus.frameBytes=32;transfers=0;
    assert(hes_goodix_irq(&g) && transfers==2 && reported==1 && g.warm()==8);
    assert(g.bus.retryBytes==bytes && g.bus.frameBytes==bytes);
    send();assert(transfers==3 && !g.bus.retryBytes);
    g.bus.frameBytes=32;transfers=0;frame[14]^=1;
    assert(!hes_goodix_irq(&g) && transfers==1 && !reported);
    assert(g.lastDecode==g.BadSum);
    seal();g.bus.frameBytes=32;transfers=0;failAt=2;
    assert(!hes_goodix_irq(&g) && transfers==2 && g.bus.failure==g.bus.Transfer && g.bus.transferStatus==-7);
    failAt=0;g.bus.frameBytes=32;transfers=0;growAt=2;
    assert(!hes_goodix_irq(&g) && transfers==2 && g.bus.failure==g.bus.Decode);
    assert(g.lastDecode==g.Truncated);
    growAt=0;
    begin();bytes=8192;put(3,bytes);put(5,bytes);seal();
    assert(hes_goodix_irq(&g) && g.bus.retryBytes==8192);
    g.reset();
    begin();seal();
    for(unsigned n=0;n<bytes;n++){unsigned cap=10;assert(!g.parse(frame,n,points,&cap));}
    put(16,65535);seal();assert(!hes_goodix_irq(&g) && g.lastDecode==g.BadBlock);
    begin();put(16,12);seal();assert(!hes_goodix_irq(&g) && g.lastDecode==g.ShortMatrix);
    begin();put(5,8193);seal();assert(!hes_goodix_irq(&g) && g.lastDecode==g.BadNext);
    begin();frame[10]=2;seal();assert(!hes_goodix_irq(&g) && g.lastDecode==g.BadBlock);
    begin();frame[10]=0;send();assert(!reported && g.lastDecode==g.ValidHeader);
    for(unsigned start=0;start<4;start++)for(unsigned axis:{1u,2u}){
        hes::Orientation o{};
        for(unsigned c:{start,start^axis,start^3u,start^axis^3u}){
            HesFinger finger={1,c&1?hes::maxX:0,c&2?hes::maxY:0};
            for(int r=0;r<6;++r)o.observe(&finger,1);
            o.observe(nullptr,0);
        }
        assert(o.done && o.swap==(axis==2));
        HesFinger tl={0,start&1?hes::maxX:0,start&2?hes::maxY:0};
        o.apply(tl);assert(!tl.x && !tl.y);
        unsigned tr=start^axis;
        HesFinger p={0,tr&1?hes::maxX:0,tr&2?hes::maxY:0};
        o.apply(p);assert(p.x==hes::maxX && !p.y);
    }
    g.autoSensitivity=true;g.reset();begin();
    for(int i=0;i<8;i++)send();
    assert(g.threshold==128);
    sample(10,16,75);send();assert(!reported);
    sample(10,16,300);send();assert(reported==1);
    // Opposite polarity neighbors must not form a synthetic fingertip.
    for(unsigned id:{10u,11u}){
        g.reset();begin(id);
        for(int i=0;i<8;++i)send();
        sample(10,16,350);put(28+2*(11*44+16),2650);
        for(int i=0;i<20;++i){send();assert(!reported && !g.active);}
        for(int delta:{-350,350}){
            sample(10,16,delta);send();assert(reported==1);
            unsigned saved=g.prior[0].id;
            sample(10,16,delta*3/10);send();
            assert(reported==1 && g.prior[0].id==saved);
            sample(10,16,delta);send();assert(reported==1 && g.prior[0].id==saved);
            sample(10,16,delta*3/10);send();assert(reported==1);
            send();assert(!reported);
            send();assert(!reported);
            sample(10,16,delta);send();assert(reported==1);
            begin(id);send();assert(!reported && !g.active);
        }
    }
    // Stock HAL replay in goodix_stock.py selects the last complete
    // matrix. Exercise both orders and two distinct resting levels.
    auto pair=[&](unsigned last,bool pressed){
        begin(last);
        if(pressed)sample(10,16,900);
        unsigned block=bytes-20;
        memcpy(frame+16+block,frame+16,block);
        put(18,21-last);
        for(unsigned i=0;i<hes::Goodix::cells;i++){
            put(28+2*i,6000);
            if(last==11)put(28+block+2*i,(frame[28+block+2*i]+256u*frame[29+block+2*i])+1000);
        }
        bytes+=block;
        frame[10]=2;put(3,bytes);put(5,bytes);
    };
    g.reset();
    for(unsigned i=0;i<16;i++){
        pair(10+(i&1),false);
        seal();
        assert(g.probe()==g.Changed || g.bus.frameBytes==bytes);
        send();assert(!reported);
    }
    for(unsigned i=0;i<12;i++){
        pair(10+(i&1),true);send();
        assert(reported==1 && points[0].id==0 && points[0].x==11*23040/28);
    }
    pair(10,false);send();assert(!reported);
    put(16+12+2*hes::Goodix::cells,6);seal();assert(!hes_goodix_irq(&g) && !reported);
    g.reset();
    for(unsigned i=0;i<16;i++){begin(10+(i&1));send();assert(!reported);}
    for(unsigned i=0;i<8;i++){
        begin(10+(i&1));sample(3,3,700);send();
        assert(reported==1 && points[0].id==0);
    }
    g.reset();begin(11);send();assert(!reported);
    // HyCcrc saw both a cluster overflow and a torn body. A finger already
    // held on the next good scan must not become the new quiet reference.
    for(unsigned id:{10u,11u}){
        for(unsigned reason:{unsigned(g.BadPoints),unsigned(g.BadBodySum)}){
            g.reset();begin(id);
            for(int i=0;i<8;i++)send();
            sample(10,16,900);send();assert(reported==1);
            begin(id);
            if(reason==g.BadPoints)for(unsigned i=0;i<11;i++)sample(2,3*i,900);
            seal();
            if(reason==g.BadBodySum)frame[30]^=1;
            unsigned before=cancels;
            assert(!hes_goodix_irq(&g) && g.lastDecode==reason);
            assert(cancels==before+1 && !reported && !g.active);
            begin(id);sample(10,16,900);
            for(int i=0;i<9;i++){send();assert(reported==1 && g.warm()==8);}
            begin(id);send();assert(!reported);
            frame[30]^=1;
            assert(!hes_goodix_irq(&g) && g.reference[id-10].warm==8);
            assert(!hes_goodix_irq(&g) && !g.reference[id-10].warm);
        }
    }
    static_assert(hes::probeTicks(false,false,false)*2==8);
    static_assert(hes::probeTicks(false,false,true)*2==4);
    static_assert(hes::probeTicks(false,true,false)==1);
    static_assert(hes::probeTicks(true,true,true)==125);
    g.stabilize=true;
#ifdef HES_TOUCH_QUIET_START
    // Run the original suite after an expired window, including resets.
    g.quiet.expire();
#endif
    for(unsigned id:{10u,11u})for(int delta:{-900,900}){
        g.reset();begin(id);
        for(unsigned i=0;i<8;i++)send();
        const unsigned unconfirmed=hes_touch_path[1],bad=hes_touch_path[0];
        sample(10,16,delta);send();send();assert(reported==1);
        assert(hes_touch_path[1]==unconfirmed+1);
        assert(!g.liftAfterBlank(g.probe(),74));
        // A blank matrix followed by an unchanged header has no second
        // scan to retire the contact held by qualify().
        begin(id);send();assert(reported==1 && g.missing && !g.decoded);
        assert(hes_touch_path[1]==unconfirmed+1);
        for(unsigned tick=2;tick<=12;tick+=2){
            auto state=g.probe();
            assert(state==g.Unchanged && g.liftAfterBlank(state,tick)==(tick==12));
        }
        for(auto state:{g.Changed,g.Invalid,g.SpiError})assert(!g.liftAfterBlank(state,12));
        hes_touch_cancel();g.clearTracks();
        assert(!reported && !g.liftAfterBlank(g.Unchanged,14) && g.warm()==8);
        sample(10,16,delta);send();send();assert(reported==1);
        auto overflow=[&](){
            begin(id);
            for(unsigned j=0;j<11;j++)sample(2,3*j,delta);
            seal();
            return hes_goodix_irq(&g);
        };
        unsigned before=publications,stops=cancels,track=points[0].id;
        assert(overflow() && g.lastDecode==g.BadPoints && g.bus.failure==g.bus.None);
        assert(reported==1 && g.missing && !g.decoded && g.liftAfterBlank(g.probe(),12));
        assert(publications==before && cancels==stops);
        begin(id);sample(11,16,delta);send();
        assert(reported==1 && points[0].id==track && !g.missing);
        assert(overflow());
        begin(id);send();assert(!reported && !g.active); // overflow then blank
        sample(10,16,delta);send();
        assert(!overflow() && !reported && !g.active); // unconfirmed press
        begin(id);sample(10,16,delta);send();send();assert(reported==1);
        assert(overflow() && reported==1);
        assert(!overflow() && !reported && cancels==stops+2);
        assert(hes_touch_path[0]==bad+5);
        assert(!g.active && !g.confirmed && g.reference[id-10].warm==8);
        begin(id);sample(10,16,delta);
        for(unsigned i=0;i<10;i++){send();assert(reported==(i!=0));}
        begin(id);
        for(unsigned i=0;i<12;i++){send();assert(reported==(i==0));}
        assert(!g.active && !g.missing);
    }
    puts("Goodix isolated overflow, continued drag, silent lift and repeated overflow cancellation passed");
    for(unsigned id:{10u,11u})for(int stripe:{-180,180})for(int axis:{0,1}){
        g.reset();begin(id);
        for(int j=0;j<8;j++)send();
        const unsigned unconfirmed=hes_touch_path[1];
        auto scan=[&](bool first,bool second){
            begin(id);
            for(int x=0;x<28;x++)for(int y=0;y<44;y++){
                int value=3000;
                if(axis?x==10:y==16)value+=stripe;
                if(first && (x==10||x==11) && y==16)value+=350;
                if(second && (x==22||x==23) && y==34)value-=350;
                put(28+2*(x*44+y),value);
            }
            send();
        };
        scan(false,false);assert(!reported && !g.decoded);
        for(int j=0;j<73;j++){
            scan(true,false);assert(!reported && g.decoded==1);
            scan(false,false);assert(!reported);
        }
        assert(hes_touch_path[1]==unconfirmed+73);
        // Independent, checksummed bursts after sustained single-scan noise.
        // The original two-scan control should admit each burst once.
        unsigned presses=0;
        for(int j=0;j<100;j++){
            const int duration=2+j%3;
            for(int k=0;k<duration;k++){
                scan(true,false);
                if(k==1 && reported)++presses;
#ifdef HES_TOUCH_STABILITY
                assert(!reported && g.noisy);
#endif
            }
            scan(false,false);scan(false,false);
            assert(!reported);
        }
#ifdef HES_TOUCH_STABILITY
        assert(!presses && hes_touch_stability[6]>=100);
        const auto admitted=hes_touch_stability[5];
        for(int j=1;j<=5;j++){
            scan(true,false);
            assert(reported==(j==5));
        }
        const auto first=points[0].id;
        for(int j=1;j<=5;j++){
            scan(true,true);
            assert(points[0].id==first && reported==(j==5?2u:1u));
        }
        assert(hes_touch_stability[5]==admitted+2);
        scan(true,false);assert(reported==2);
        scan(true,false);assert(reported==1);
        scan(false,false);assert(reported==1);
        scan(false,false);assert(!reported);
        for(int j=0;j<3;j++)scan(true,false);
        assert(!reported);
        g.clearTracks();
        for(int j=0;j<4;j++){scan(true,false);assert(!reported);}
        scan(true,false);assert(reported==1);
#else
        assert(presses==100);
#endif
        for(int j=0;j<32;j++)scan(false,false);
#ifdef HES_TOUCH_STABILITY
        assert(!g.noisy && !g.churn);
#endif
        scan(true,false);assert(!reported);
        scan(true,false);assert(reported==1);
        unsigned saved=points[0].id;
        assert(points[0].x==11*23040/28);
        scan(false,false);assert(reported==1 && !g.decoded);
        scan(true,false);assert(reported==1 && points[0].id==saved);
        scan(true,true);assert(reported==1);
        scan(true,true);assert(reported==2);
        scan(true,false);assert(reported==2);
        scan(true,false);assert(reported==1 && points[0].id==saved);
        scan(false,false);assert(reported==1);
        scan(false,false);assert(!reported && !g.active);
        scan(true,false);g.clearTracks();scan(true,false);assert(!reported);
        scan(true,false);assert(reported==1);
        frame[30]^=1;assert(!hes_goodix_irq(&g) && !reported && !g.confirmed);
    }
    g.stabilize=false;g.reset();
    puts("Goodix 800 synthetic short bursts, sustained contacts and return to two-scan mode OK");
    puts("Goodix row/column rejection, isolated spikes, two-scan press/lift and independent slots passed");
    puts("Goodix isolated failure, held contact, release and repeated-error reset passed");
    puts("Goodix mixed matrix order, independent calibration, slot continuity and short block rejection passed");
    assert(hes::sourceRate(0,0,0)==19200000 && hes::sourceRate(0x200,0,0)==0);
    assert(hes::sourceRate(0x101,0,0)==600000000);
    assert(hes::sourceRate(0x1601,1,~2u)==100000000);
    for(unsigned os:{1u,2u}){
        hes::SpiClock c{};
        c.consider(19200000,0,os);assert(c.actual==9600000);
        c.consider(600000000,1,os);assert(c.actual==10000000 && c.level==1);
    }
    puts("Goodix eight orientations, sensitivity and DFS clock passed");
    puts("THESCI1500 simulated SPI, both matrix types, IDs, release and bounds passed");
#ifdef HES_TOUCH_STABILITY
    persistentOffset(spi);
#endif
#ifdef HES_TOUCH_QUIET_START
    quietLimits(spi);
    quietAdaptive(spi);
    quietDrift(spi);
    shengFrameGuard(spi);
#endif
#ifdef HES_DRAG_GUARD
    continuousDrag(spi);
#endif
    return 0;
}
