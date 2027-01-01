// Reuse the SPI mock and checksummed THESCI1500 packet builder.
#define main normal_goodix_suite
#include "goodix.cpp"
#undef main
int main(){
    static hes::Goodix g;
    geni_spi spi{};spi.cur_speed_hz=10000000;
    assert(g.configure(&spi));
    auto scan=[&](unsigned type,unsigned channels,unsigned delta=0){
        begin(type-10);
        unsigned off=bytes-4;
        bytes+=14+channels*2;
        put(3,bytes);put(5,bytes);frame[10]=2;
        put(off,14+channels*2);put(off+2,type);
        for(unsigned i=0;i<channels;i++)put(off+14+2*i,35000+delta);
        sample(6,8,-int(delta));
        seal();
        g.bus.frameBytes=bytes;
        assert(hes_goodix_irq(&g) && !publications && !g.active);
    };
    for(unsigned i=0;i<32;i++)scan(20,72);
    scan(20,72,1000);
    assert(g.afe.paired==33 && !g.afe.absent && g.afe.selfBytes==158);
    assert(g.afe.layout==((1u<<20)|(1u<<10)));
    assert(g.afe.self.rise==1000 && g.afe.mutual.fall==1000);
    scan(21,72);assert(g.afe.warm[1]==1 && g.afe.warm[3]==1);
    scan(21,71);assert(g.afe.absent==1 && g.afe.shortSelf==1);
    begin();seal();g.bus.frameBytes=bytes;
    assert(hes_goodix_irq(&g) && g.afe.absent==2 && !g.afe.selfBytes);
    auto total=g.afe.frames;
    frame[31]^=1;
    assert(!hes_goodix_irq(&g) && g.afe.frames==total && !publications);
    puts("THESCI1500 audit: dual blocks, unsigned ranges, missing/short self, checksum, no HID calls OK");
}
