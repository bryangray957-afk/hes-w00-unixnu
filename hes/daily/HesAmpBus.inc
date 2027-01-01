// Port 24 as enumerated by .117: QUPv3 I2C hub SE4. FS19v4 uses
// a one-byte address and big-endian 16-bit data, like Iceland's TFA.
extern "C" bool hes_gcc_update(uintptr_t,unsigned,unsigned,unsigned,unsigned *);
struct AmpBus {
    AudioCtx *a;
    Region hub{},se{},sda{},scl{},sdz{},lpi{};
    bool canReset=false,deferred=false;
    unsigned lastOp=0,lastResult=0;
    // Each Region below is bound to one fixed register window. The
    // generated OSSharedPtr owns its mapping. Revalidate pins and bus
    // state on every open, but don't replace a live mapping on retry.
    static bool mapOnce(uint64_t base,unsigned bytes,Region &r){
        return r.va || mapRegion(base,bytes,r);
    }
    bool audioPins(){
        // Access LPASS only after *both* PRM resource votes and the VA
        // bit clock have succeeded. The only enabled node is quin-mi2s.
        if(!mapOnce(0x07766000,4*4096,lpi))return false;
        for(unsigned pin=0;pin<4;pin++){
            uintptr_t p=lpi.va+4096*pin;
            uint32_t old=rd32(p,0);
            if(old==~0u || ((old>>2)&15)>2u)return false;
            unsigned drive=pin?1:2;
            wr32(p,4,2);
            uint32_t cfg=(old&~0x3ffu)|0x200u|(drive<<6)|(2u<<2);
            wr32(p,0,cfg);
            if((rd32(p,0)&0x3ffu)!=(cfg&0x3ffu))return false;
        }
        return true;
    }
    void reset(bool enabled){
        if(canReset)wr32(sdz.va,4,enabled?2:0);
    }
    void delay(unsigned ms){IOSleep(ms);}
    // .117 gcc-canoe: hub S_AHB, CORE, SE4 on the APCS vote word.
    static constexpr uint32_t votes=(1u<<7)|(1u<<8)|(1u<<14);
    static constexpr uint32_t nack=1u<<10;
    unsigned khz=0,txCount=~0u;
    bool clock(){
        if(!hes_gcc_update(a->gccVote.va,8,votes,votes,nullptr))return false;
        for(unsigned i=0;i<100;i++){
            if(!((rd32(hub.va,0)|rd32(hub.va,4)|rd32(se.va,0x74))>>31))return true;
            IODelay(10);
        }
        return false;
    }
    bool idle()const{
        const auto base=a->se[0].va;
        return ((rd32(base,GENI_FW_REVISION)>>8)&0xff)==GENI_PROTO_I2C &&
            !(rd32(base,GENI_STATUS)&GENI_M_CMD_ACTIVE) && !(rd32(base,GENI_IF_DISABLE)&1u) &&
            !GENI_TX_FIFO_WORDS(rd32(base,GENI_TX_FIFO_STATUS)) &&
            !GENI_RX_FIFO_WORDS(rd32(base,GENI_RX_FIFO_STATUS));
    }
    bool timing(bool slow){
        a->busReady[0]=false;
        if(!clock() || !idle())return false;
        const auto base=a->se[0].va;
        // geni_i2c_hub_clk_map in .117 i2c-msm-geni.ko. The fast timing
        // of a non-hub QUP from another tablet is different.
        const uint32_t clk=slow?0x71u:0x21u;
        const uint32_t scl=slow?((10u<<20)|(11u<<10)|26u):((7u<<20)|(10u<<10)|24u);
        wr32(base,GENI_CLK_CFG,clk);
        if(rd32(base,GENI_CLK_CFG)!=clk)return false;
        wr32(base,GENI_SCL_COUNTERS,scl);
        if(rd32(base,GENI_SCL_COUNTERS)!=scl)return false;
        GeniIo io={geniRd,geniWr,reinterpret_cast<void *>(base)};
        if(geni_i2c_prepare(&a->bus[0],&io,0x51,nullptr))return false;
        khz=slow?100:400;
        a->busReady[0]=true;
        return true;
    }
    unsigned pins()const{
        return (rd32(sda.va,4)&1u)|((rd32(scl.va,4)&1u)<<1)|((rd32(sdz.va,4)&3u)<<2);
    }
    void report(unsigned reason){
        // Bits 0..2: SDA/SCL/SDZ sampled levels. Bit 3: SDZ output latch.
        const unsigned pad=rd32(sdz.va,0)&0x3fffu,io=pins();
        native_audio_stats[7]=reason;
        native_audio_stats[8]=khz;
        native_audio_stats[9]=int32_t((pad<<4)|io);
        char msg[96];
        snprintf(msg,sizeof msg,"MARK DAILY AMPPIN %u %u %u",reason,khz,(pad<<4)|io);
        hes_record(msg);
    }
    bool open(){
        deferred=false;
        a->busReady[0]=canReset=false;
        if(!mapOnce(kGcc+0x52000,4096,a->gccVote) ||
           !mapOnce(kGcc+0x23000,4096,hub) || !mapOnce(kGcc+0x17000,4096,se))return false;
        if(!clock() || !mapOnce(0x990000,0x4000,a->se[0])){deferred=true;return false;}
        if(!idle()){
            const auto base=a->se[0].va;
            deferred=((rd32(base,GENI_FW_REVISION)>>8)&255)==GENI_PROTO_I2C &&
                (rd32(base,GENI_STATUS)&GENI_M_CMD_ACTIVE);
            return false;
        }
        if(!mapOnce(kTlmm+72*4096,4096,sda) || !mapOnce(kTlmm+73*4096,4096,scl) ||
           !mapOnce(kTlmm+173*4096,4096,sdz))return false;
        const uintptr_t wire[]={sda.va,scl.va};
        const uint32_t ctl=rd32(sdz.va,0);
        if(ctl==~0u || (ctl&0x3c))return false;
        uint32_t cfg[2]{};
        for(unsigned i=0;i<2;i++)if(!fs19::configureWire(rd32(wire[i],0),cfg[i]))return false;
        for(unsigned i=0;i<2;i++){
            wr32(wire[i],0,cfg[i]);
            if(((rd32(wire[i],0)^cfg[i])&fs19::wireMask)!=0)return false;
        }
        if(!timing(false))return false;
        // GPIO173 has mux 11 = egpio on Canoe. Match pinctrl-msm only
        // when EGPIO_PRESENT is set. SDA/SCL do not have this mux.
        const unsigned claim=(ctl&(1u<<11))?(1u<<12):0;
        const unsigned mask=fs19::wireMask|claim;
        const unsigned out=(ctl&~mask)|0x200u|claim;
        canReset=true;
        reset(false); // preload low before OE
        wr32(sdz.va,0,out);
        if(((rd32(sdz.va,0)^out)&mask) || (rd32(sdz.va,4)&2u)){
            report(1);a->busReady[0]=false;return false;
        }
        IOSleep(10);reset(true);IOSleep(10);
        if(((rd32(sdz.va,0)^out)&mask) || (rd32(sdz.va,4)&2u)==0){
            report(2);a->busReady[0]=false;reset(false);return false;
        }
        report(0);
        return true;
    }
    // Consume each IRQ once. On .117 GP1 denotes a NACK. Like
    // geni_i2c_irq(), sample TX progress before acknowledging the IRQ.
    bool wait(){
        auto &g=a->bus[0];
        const auto base=a->se[0].va;
        txCount=~0u;
        const uint64_t start=nowMs();
        for(unsigned n=0;n<80;n++){
            const unsigned irq=rd32(base,GENI_M_IRQ_STATUS);
            if(irq){
                if(irq&nack)txCount=rd32(base,0x910);
                wr32(base,GENI_M_IRQ_CLEAR,irq);
                const int result=geni_i2c_event(&g,irq);
                if(result!=GeniPending)return result==GeniDone;
            }
            if(nowMs()-start>=25)break;
            if(n<48)IODelay(10);
            else IOSleep(1);
        }
        // Finish the in-progress phase: request cancel, then abort only
        // if cancel wasn't acknowledged. Never launch the transfer again.
        for(unsigned phase=0;phase<2 && geni_i2c_busy(&g);++phase){
            geni_i2c_timeout(&g);
            for(unsigned n=0;n<20 && geni_i2c_busy(&g);++n){
                IODelay(50);
                geni_i2c_poll(&g);
            }
        }
        if(geni_i2c_busy(&g))geni_i2c_timeout(&g);
        a->busReady[0]=false;
        return false;
    }
    unsigned error(){
        const auto &g=a->bus[0];
        char msg[92];
        snprintf(msg,sizeof msg,"MARK DAILY AMPBUS %u %u %u",
                 g.timeouts?unsigned(GeniErrTimeout):unsigned(g.error),g.error_status,pins()&7u);
        hes_record(msg);
        // Only the unambiguous, completed address NACK can change timing.
        const unsigned allowed=GENI_M_CMD_DONE|GENI_M_TX_WATERMARK|GENI_M_CMD_FAILURE|nack;
        unsigned code=6;
        if(g.timeouts)code=5;
        else if(g.error==GeniErrBus && (g.error_status&~allowed)==0 &&
                (g.error_status&(nack|GENI_M_CMD_DONE))==(nack|GENI_M_CMD_DONE)){
            if(!txCount)code=3;
            else if(txCount!=~0u)code=4;
        }
        report(code);
        return code;
    }
    bool access(uint8_t chip,uint8_t reg,bool writing,uint16_t &value){
        if((chip!=0x51 && chip!=0x50) || !a->busReady[0])return false;
        lastOp=(unsigned(writing)<<16)|(unsigned(chip)<<8)|reg;
        lastResult=0x10000u;
        auto &g=a->bus[0];
        for(unsigned attempt=0;attempt<2;attempt++){
            if(geni_i2c_busy(&g) || !clock() || !idle()){
                report(7);break;
            }
            g.address=chip;
            uint8_t buf[3]={reg,uint8_t(value>>8),uint8_t(value)};
            if(writing?geni_i2c_start_write_bytes(&g,buf,3):
                       geni_i2c_start_read_bytes(&g,buf,1,2))break;
            if(wait()){
                if(!writing)value=uint16_t(((g.rx&255u)<<8)|((g.rx>>8)&255u));
                lastResult=!writing && reg==3?value:0;
                return true;
            }
            if(error()!=3 || writing || reg!=3 || !idle())break;
            if(attempt || khz!=400){
                deferred=(pins()&11u)==11u;
                break;
            }
            IOSleep(10);
            if((pins()&11u)!=11u || !timing(true))break;
            report(8);
        }
        // Keep the first failed transaction. Pair::abort still asserts
        // hardware shutdown even if the bus itself cannot safely be used.
        a->busReady[0]=false;
        return false;
    }
    bool read(uint8_t chip,uint8_t reg,uint16_t &value){
        uint16_t received=0;
        if(!access(chip,reg,false,received))return false;
        value=received;
        return true;
    }
    bool write(uint8_t chip,uint8_t reg,uint16_t value){
        return access(chip,reg,true,value);
    }
    template<class Pair,class Live,class Log> bool coldStart(Pair &pair,Live online,Log failed){
        constexpr unsigned waitMs[]={80,320,1000};
        for(unsigned n=0;online();++n){
            const bool opened=open();
            if(opened && pair.init())return true;
            failed(opened,lastOp,lastResult);
            if(!deferred || n>=3 || pair.present || pair.playing)return false;
            // Only retry a busy controller before touching reset, or a
            // completed address NACK during identity reads. Pair::abort
            // must have latched SDZ low. Never replay a register write.
            if(opened && (!canReset || (rd32(sdz.va,4)&2u) || !idle()))return false;
            delay(waitMs[n]);
        }
        return false;
    }
};
