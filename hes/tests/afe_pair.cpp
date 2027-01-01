#define main normal_goodix_suite
#include "goodix.cpp"
#undef main
int main(){
    static hes::Goodix g;
    geni_spi spi{};spi.cur_speed_hz=10000000;
    g.stabilize=g.autoSensitivity=true;
    assert(g.configure(&spi));
    unsigned tick=0,extra=0;
    bool wrap=false;
    int shift=0;
    bool palm=false,spike=false;
    auto scan=[&](int x,int lines=0,int channels=72,int nodes=3,unsigned type=10){
        begin(type);
        unsigned off=bytes-4;
        if(channels){
            bytes+=14+2*channels;
            put(off,14+2*channels);put(off+2,type+10);frame[10]=2;
            for(int i=0;i<channels;i++)put(off+14+2*i,32760+(i<lines?900:0));
        }
        put(3,bytes);put(5,bytes);
        int base=32760+shift;
        for(unsigned i=0;i<g.cells;i++)put(28+2*i,base+((i+tick)%3==0?90:-60));
        if(palm)for(unsigned i=0;i<7;i++)for(unsigned j=0;j<8;j++)
            put(28+2*((i+3)*44+j+12),base+1600);
        if(spike)put(28+2*300,base+900);
        if(wrap){
            for(unsigned i=0;i<g.cells;i++)put(28+2*i,32760);
            if(tick%20<6)for(int j:{0,1,44})put(28+2*(10*44+8+j),32820);
        }
        for(unsigned j=0;j<extra;j++){
            unsigned node=(5+8*(j%3))*44+5+18*(j/3);
            for(unsigned k:{0u,1u,44u})put(28+2*(node+k),base-1600);
        }
        if(x>=0){
            for(int i=0;i<nodes;i++)put(28+2*((x+i%2)*44+13+i/2),base-1600);
        }
        ++tick;seal();g.bus.frameBytes=bytes;
        assert(hes_goodix_irq(&g));
    };
    for(int i=0;i<340;i++){scan(-1);assert(!reported);}
    assert(g.threshold==600 && g.reference[0].noise<=150);
    wrap=true;
    for(int i=0;i<400;i++){scan(-1);assert(!reported);}
    wrap=false;
    for(int i=0;i<12;i++){scan(-1,6);assert(!reported);}
    for(int i=0;i<10;i++){scan(5,6,0);assert(!reported);}
    scan(5,6,71);assert(!reported && g.selfCap.absent==11);
    scan(5);scan(5);assert(!reported);
    scan(-1);assert(!reported);
    scan(5);scan(5);scan(5);assert(reported==1);
    auto id=points[0].id;
    for(int i=0;i<44;i++){
        scan(5+(i<22?i:43-i)/2,6);
        assert(reported==1 && points[0].id==id);
    }
    scan(5,0,0);assert(reported==1);
    scan(5);assert(reported==1 && points[0].id==id);
    scan(-1,6);scan(-1,6);assert(!reported);
    for(int i=0;i<6;i++){scan(5,0,72,2);assert(!reported);}
    for(int i=0;i<3;i++)scan(5,6,72,2);
    assert(reported==1);
    scan(-1);scan(-1);assert(!reported);
    for(int i=0;i<4;i++){scan(5,32);assert(!reported);}
    assert(g.selfCap.wide && g.selfCap.broad>=4);
    scan(-1);scan(-1);assert(!reported);
    extra=6;
    for(int i=0;i<6;i++)scan(-1,12);
    assert(reported==6);
    extra=2;scan(-1);scan(-1);assert(reported==2);
    extra=0;scan(-1);scan(-1);assert(!reported);
    for(int i=0;i<10;i++)scan(-1,0,72,3,11);
    assert(g.selfCap.warm[1]==8 && g.selfCap.warm[0]==8);
    const int lit=g.reference[0].baseline[0],other=g.reference[1].baseline[0];
    const auto paired=g.selfCap.paired;
    g.panelDark(true);shift=-3000;
    for(int i=0;i<96;i++){scan(5,6);assert(!reported);}
    assert(g.selfCap.paired==paired && g.reference[0].baseline[0]==lit);
    g.panelDark(false);shift=1500;
    // The raw offset exceeds palm rejection but never trips drift reset.
    // Keep a real hand out of the reference, including a held wake.
    for(int i=0;i<32;i++){scan(5,6);assert(!reported && !g.wake.rebases);}
    for(int i=0;i<15;i++)scan(-1);
    assert(g.wake.waiting && !g.wake.rebases);
    scan(-1,0,0);
    for(int i=0;i<15;i++)scan(-1);
    assert(!g.wake.rebases);
    scan(-1);
    assert(g.wake.rebases==1 && g.wake.waiting && g.quiet.complete());
    assert(g.reference[0].baseline[0]>lit+1200*256 && g.reference[1].baseline[0]==other);
    for(int i=0;i<4;i++)scan(-1);
    assert(!g.wake.waiting);
    for(int i=0;i<4;i++)scan(5,6);
    assert(reported==1);
    scan(-1);scan(-1);assert(!reported);
    g.panelDark(true);scan(-1);g.panelDark(false);
    palm=true;
    for(int i=0;i<64;i++){scan(-1);assert(!reported && g.wake.waiting);}
    palm=false;
    for(int i=0;i<12;i++){scan(5);assert(g.wake.waiting && !reported);}
    spike=true;
    for(int i=0;i<4;i++)scan(-1);
    spike=false;
    assert(!g.wake.waiting && g.wake.rebases==1);
    for(int i=0;i<4;i++)scan(5,6);
    assert(reported==1);
    scan(-1);scan(-1);g.panelDark(true);scan(-1);g.panelDark(false);
    shift=3000;
    const auto before=g.selfCap.relearned;
    for(int i=0;i<100;i++){scan(6,6);assert(!reported && g.selfCap.relearned==before);}
    for(int i=0;i<96;i++){scan(-1,6);assert(!reported);}
    assert(!g.wake.waiting && g.wake.rebases==2 && g.selfCap.relearned>before);
    for(int i=0;i<5;i++)scan(8,12);
    assert(reported==1);
    scan(-1);scan(-1);g.selfCap.reset();
    assert(!g.selfCap.warm[0] && !g.selfCap.warm[1] && !g.selfCap.stable[0]);
    puts("Goodix lit reference, wake offset, missing pair, held finger, real palm, isolated noise and resume OK");
    puts("Paired AFE: unsigned crossover, self only, flat, strict noise, loss, 44 moving frames and lift OK");
}
