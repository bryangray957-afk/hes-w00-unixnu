// Simulate HES-W00's two FS19s, TLMM and the actual GENI FIFO state machine.
#include <cassert>
#include <cstdio>
#include <map>
#include <vector>
#include <initializer_list>
#include "HesFs.h"
#include "HesAudioRecovery.h"
#include "GeniI2c.h"
constexpr uintptr_t kGcc=0x100000,kTlmm=0xf100000,engine=0x990000;
constexpr uintptr_t sdz=kTlmm+173*4096,sda=kTlmm+72*4096,scl=kTlmm+73*4096;
static unsigned mapped=0,live=0;
struct Region {
    uintptr_t va=0;
    ~Region(){if(va){assert(live);--live;}}
};
struct AudioCtx {Region gccVote,se[1];GeniI2c bus[1];bool busReady[1];};
enum Test {Good,Address,Data,NoReply,NoCancel,NoAbort,Timeout,Foreign,Stale,Stuck,ResetDown,
           ResetUp,NoReadback,Clock,BusActive,NonIdentity,WriteFault,Unknown,WrongChip,Wire,Unreadable};
static struct {
    Test test;
    uint64_t us;
    std::map<uintptr_t,uint32_t> reg;
    std::vector<unsigned> reset;
    uint16_t chip[2][256];
    unsigned device,selected,requests,reads,writes,cancels,aborts,slow;
} sim;
static int native_audio_stats[16];
static uint64_t nowMs(){return sim.us/1000;}
static void IODelay(unsigned us){sim.us+=us;}
static void IOSleep(unsigned ms){sim.us+=ms*1000;}
static void hes_record(const char *){}
static bool mapRegion(uintptr_t base,unsigned,Region &r){
    assert(base==engine || base==sdz || base==sda || base==scl ||
           base==kGcc+0x52000 || base==kGcc+0x23000 || base==kGcc+0x17000 ||
           base==0x07766000);
    assert(!r.va);r.va=base;++mapped;++live;return true;
}
static uint32_t rd32(uintptr_t base,unsigned off){
    auto &r=sim.reg;
    if(base==engine && off==GENI_RX_FIFO)r[base+GENI_RX_FIFO_STATUS]=0;
    if(base==sdz && off==4 && sim.test==ResetDown)return 2;
    return r[base+off];
}
static void wr32(uintptr_t base,unsigned off,uint32_t v){
    auto &r=sim.reg;
    if(base==sdz){
        sim.reset.push_back(off==4?v:4);
        if(sim.test==ResetUp && off==4 && v==2)return;
        if(sim.test==NoReadback && !off)return;
    }
    if(base!=engine){r[base+off]=v;return;}
    auto &irq=r[base+GENI_M_IRQ_STATUS];
    assert(base==engine);
    if(off==GENI_M_IRQ_CLEAR){irq&=~v;return;}
    if(off==GENI_CLK_CFG && sim.test==Clock)return;
    r[base+off]=v;
    if(off==GENI_SCL_COUNTERS){
        if(r[base+GENI_CLK_CFG]==0x71){assert(v==0xa02c1a);++sim.slow;}
        else assert(r[base+GENI_CLK_CFG]==0x21 && v==0x702818);
    }
    if(off==GENI_M_CMD_CTRL){
        if(v==GENI_CMD_CTRL_CANCEL){
            ++sim.cancels;
            if(sim.test==Timeout)irq=GENI_M_CMD_CANCEL;
        }else{
            assert(v==GENI_CMD_CTRL_ABORT);
            ++sim.aborts;
            if(sim.test!=NoAbort)irq=GENI_M_CMD_ABORT;
        }
    }
    if(off==GENI_M_CMD0){
        assert(r[sdz+4]&2);
        const unsigned addr=(v>>9)&127;
        assert(addr==0x51 || addr==0x50);
        sim.device=addr&1;
        if(v>>27==GENI_OP_WRITE){
            ++sim.requests;
            if(sim.test==Timeout || sim.test==NoCancel || sim.test==NoAbort)return;
            const bool first=sim.requests==1;
            if((first && (sim.test==Address || sim.test==Data || sim.test==Stuck ||
                          sim.test==NonIdentity || sim.test==WriteFault || sim.test==Unknown)) ||
               sim.test==NoReply){
                irq=0x40000409; // xJ1Zsu
                r[base+0x910]=sim.test==Data?1:0;
                if(sim.test==Unknown)irq|=1u<<12;
                if(sim.test==Stuck)r[sda+4]=0;
                return;
            }
            irq=GENI_M_TX_WATERMARK;
        }else{
            assert(v>>27==GENI_OP_READ && r[base+GENI_RX_LEN]==2);
            const unsigned data=sim.chip[sim.device][sim.selected];
            r[base+GENI_RX_FIFO]=(data>>8)|((data&255)<<8);
            r[base+GENI_RX_FIFO_STATUS]=1;
            irq=GENI_M_CMD_DONE;
            ++sim.reads;
        }
    }
    if(off==GENI_TX_FIFO){
        sim.selected=v&255;
        if(r[base+GENI_TX_LEN]==1)assert(r[base+GENI_M_CMD0]&GENI_STOP_STRETCH);
        else{
            assert(r[base+GENI_TX_LEN]==3 && !(r[base+GENI_M_CMD0]&GENI_STOP_STRETCH));
            sim.chip[sim.device][sim.selected]=uint16_t((v&0xff00)|((v>>16)&255));
            ++sim.writes;
        }
        irq=GENI_M_CMD_DONE;
    }
}
static uint32_t geniRd(void *ctx,unsigned off){return rd32(uintptr_t(ctx),off);}
static void geniWr(void *ctx,unsigned off,unsigned v){wr32(uintptr_t(ctx),off,v);}
extern "C" bool hes_gcc_update(uintptr_t va,unsigned off,unsigned mask,unsigned value,unsigned *added){
    assert(!added && off==8 && va==kGcc+0x52000 && mask==value);
    unsigned old=rd32(va,off);
    if(old==~0u)return false;
    if((old&mask)!=value)wr32(va,off,old|value);
    return (rd32(va,off)&mask)==value;
}
#include "HesAmpBus.inc"
int main(){
    // The service owns its GCC and GENI windows for its entire lifetime.
    // The six scoped ones must be reused on every reopen, then released.
    {
        AudioCtx a{};
        sim={};
        auto &r=sim.reg;
        r[engine+GENI_FW_REVISION]=GENI_PROTO_I2C<<8;
        r[sda+4]=r[scl+4]=1;r[sdz]=0x2000;
        for(unsigned life=0;life<3;++life){
            {
                AmpBus bus{&a};
                for(unsigned n=0;n<64;++n){
                    assert(bus.open() && bus.audioPins());
                    bus.reset(false);
                    assert(live==8 && mapped==8+life*6);
                }
            }
            assert(live==2);
        }
    }
    assert(!live);
    puts("HES FS19: 192 reopens, six scoped windows and two service windows released OK");
    hes::pcm::Launch launch{};
    for(unsigned i=0;i<4;i++){
        assert(launch.claim() && !launch.claim());
        launch.release(); // failed allocation / late GLINK
    }
    assert(launch.claim());
    launch.commit();launch.release();
    assert(!launch.claim());
    for(unsigned failures=0;failures<=5;++failures){
        unsigned attempts=0,ms=0;
        bool up=hes::pcm::publish([&](){
            ++attempts;
            return attempts>failures?1:attempts%2?-1:-2;
        },[&](unsigned delay){ms+=delay;});
        assert(up==(failures<4) && attempts==(up?failures+1:4));
        assert(ms<=1300);
    }
    assert(!hes::pcm::publish([](){return -3;},[](unsigned){assert(false);}));
    for(Test t:{Good,BusActive,NoReply,Data,Timeout,WrongChip,Unknown,Stuck}){
        sim={};sim.test=t;
        auto &r=sim.reg;
        r[engine+GENI_FW_REVISION]=GENI_PROTO_I2C<<8;
        r[sda+4]=r[scl+4]=1;r[sdz]=0x2000;
        for(auto &chip:sim.chip)chip[3]=0x5500;
        if(t==BusActive)r[engine+GENI_STATUS]=GENI_M_CMD_ACTIVE;
        if(t==WrongChip)sim.chip[0][3]=0x5400;
        AudioCtx a{};AmpBus bus{&a};fs19::Pair<AmpBus> pair{bus};
        unsigned failures=0;
        bool ok=bus.coldStart(pair,[](){return true;},[&](bool opened,unsigned,unsigned){
            ++failures;
            assert(!sim.writes && !pair.playing && !(r[sdz+4]&2));
            if(t==NoReply || t==BusActive){
                assert(opened==(t==NoReply));
                sim.test=Good;r[engine+GENI_STATUS]=0;
            }
        });
        const bool ready=t==Good || t==BusActive || t==NoReply;
        assert(ok==ready && failures==(t==Good?0u:1u));
        if(ok)pair.abort();
    }
    unsigned cases=0;
    for(unsigned ext:{0u,1u<<11})for(unsigned k=0;k<=Unreadable;k++){
        ++cases;
        sim={};
        sim.test=Test(k);
        AudioCtx a{};
        AmpBus bus{&a};
        auto &r=sim.reg;
        r[engine+GENI_FW_REVISION]=GENI_PROTO_I2C<<8;
        r[sda+4]=r[scl+4]=1;
        r[sdz]=ext|0x2000;
        for(auto &chip:sim.chip)chip[3]=0x5500;
        if(k==Foreign)r[sdz]=4;
        if(k==BusActive)r[engine+GENI_STATUS]=GENI_M_CMD_ACTIVE;
        if(k==Stale)r[engine+GENI_RX_FIFO_STATUS]=1;
        if(k==Wire)r[sda]=8;
        if(k==Unreadable)r[kGcc+0x52008]=~0u;
        if(k==WrongChip)sim.chip[0][3]=0x5400;
        if(!bus.open()){
            assert(!sim.requests && !a.busReady[0]);
            if(k==ResetDown || k==NoReadback || k==ResetUp)assert(r[sdz+4]==0);
            else assert(sim.reset.empty() && (k==Foreign || k==BusActive || k==Stale ||
                                             k==Wire || k==Clock || k==Unreadable));
            continue;
        }
        assert((sim.reset==std::vector<unsigned>{0,4,2}));
        assert(r[sdz]==(ext?0x1a00u:0x200u));
        assert(r[sda]==0x2007 && r[scl]==0x2007);
        assert(sim.us==20000 && !sim.slow);
        fs19::Pair<AmpBus> pair{bus};
        if(k==WriteFault){
            assert(!bus.write(0x51,0x10,1) && !bus.write(0x51,0x10,1));
        }else if(k==NonIdentity){
            uint16_t value=123;
            assert(!bus.read(0x51,0xab,value) && value==123);
        }else if(k==Good || k==Address){
            assert(pair.init() && sim.writes && sim.reads>=4 && !pair.playing);
            assert(bus.khz==(k==Address?100u:400u));
            assert(sim.slow==(k==Address));
            assert(!pair.abort() && r[sdz+4]==0);
            continue;
        }else{
            assert(!pair.init() && !pair.present && !pair.playing && r[sdz+4]==0);
        }
        assert(!sim.writes && sim.us<=60000);
        assert(sim.requests==((k==NoReply || k==WrongChip)?2u:1u));
        assert(sim.slow==(k==NoReply));
        assert(sim.cancels==(k==Timeout || k==NoCancel || k==NoAbort));
        assert(sim.aborts==(k==NoCancel || k==NoAbort));
        if(k==Data)assert(native_audio_stats[7]==4);
        if(k==Unknown)assert(native_audio_stats[7]==6);
        if(k==Timeout || k==NoCancel || k==NoAbort)assert(native_audio_stats[7]==5);
    }
    printf("HES FS19 hub, SDZ, dual IDs, FIFO, NACK, recovery and no write replay, %u cases OK\n",cases);
}
