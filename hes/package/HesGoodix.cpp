#include "HesGoodix.h"
#include "HesTouchPath.h"
extern "C" { unsigned hes_touch_path[7]; }
#ifdef HES_TOUCH_QUIET_START
extern "C" { unsigned hes_touch_quiet[7]; }
namespace {
enum QuietCount { Training, Evaluated, RawSeed, Cleared, Positive, Negative, Discarded };
void countQuiet(QuietCount index){
    __atomic_add_fetch(hes_touch_quiet+index,1u,__ATOMIC_RELAXED);
}
}
void hes::Goodix::QuietStart::discard(unsigned index){
    if(!band[index].used)return;
    // Never apply offsets to a replacement baseline or re-arm on a held drag.
    __builtin_memset(&band[index],0,sizeof(band[index]));
    countQuiet(Discarded);
}
#endif
#ifdef HES_TOUCH_STABILITY
extern "C" { unsigned hes_touch_stability[7]; }
namespace {
enum Stability { Scans, Churn, Strict, Enter, Postponed, Admitted, Interrupted };
void observeStability(Stability index){
    __atomic_add_fetch(hes_touch_stability+index,1u,__ATOMIC_RELAXED);
}
}
#endif
extern "C" void hes_goodix_sleep(unsigned);
namespace {
unsigned le(const uint8_t *p){return p[0]|(unsigned(p[1])<<8);}
hes::Goodix::FrameStatus inspect(const uint8_t *p){
    using G=hes::Goodix;
    const unsigned length=le(p+3),next=le(p+5);
    if(length<20 || length>hes::maxFrame || (length&1)){
        if(p[0]==0 || p[0]==255){
            unsigned i=1;
            while(i<16 && p[i]==p[0])++i;
            if(i==16)return p[0]?G::HighHeader:G::EmptyHeader;
        }
        return G::BadLength;
    }
    if(next<20 || next>hes::maxFrame)return G::BadNext;
    unsigned sum=0;
    for(unsigned i=0;i<14;i++)sum+=p[i];
    return sum==le(p+14)?G::ValidHeader:G::BadSum;
}
unsigned checkedLength(const uint8_t *p,unsigned n){
    return n>=16 && inspect(p)==hes::Goodix::ValidHeader?le(p+3):0;
}
unsigned largerFrame(const uint8_t *p,unsigned n){
    return n>=16 && le(p+3)>n ? checkedLength(p,n) : 0;
}
hes::Goodix::FrameStatus unpack(const uint8_t *p,unsigned n,const uint8_t *&matrix,
                                unsigned &type,unsigned &next,unsigned &matrices){
    using G=hes::Goodix;
    if(!p || n<20 || n>hes::maxFrame)return G::Truncated;
    auto header=inspect(p);
    if(header!=G::ValidHeader)return header;
    unsigned length=le(p+3);
    if(length>n)return G::Truncated;
    next=le(p+5);
    unsigned end=length-4;
    unsigned sum=0;
    for(unsigned i=0;i<end;i+=2)sum+=le(p+i);
    if(sum!=(le(p+end)|(le(p+end+2)<<16)))return G::BadBodySum;
    unsigned off=16;
    matrix=nullptr;type=matrices=0;
    for(unsigned i=0;i<p[10];i++){
        if(end-off<4)return G::BadBlock;
        unsigned bytes=le(p+off), id=le(p+off+2);
        if(bytes<4 || bytes>end-off)return G::BadBlock;
        if(id==10 || id==11){
            // THESCI1500 vendor_parse_ioctrl_frame visits every block,
            // placing both types in the same matrix output buffer.
            if(bytes<12+2*G::cells)return G::ShortMatrix;
            ++matrices;
            type=id;
            matrix=p+off+12;
        }
        off+=bytes;
    }
    return G::ValidHeader;
}
bool decodeRaw(void *ctx,const uint8_t *p,unsigned n,HesFinger *out,unsigned *count){
    auto &g=*static_cast<hes::Goodix *>(ctx);
    if(g.parse(p,n,out,count))return true;
    // A validated header with a torn body can occur as the controller
    // advances. The failed checksum precedes all calibration/point state.
    // Share the two-transfer bound with the existing length recovery.
    if(g.lastDecode!=hes::Goodix::BadBodySum || g.bus.retryBytes)return false;
    g.checksumRetry=true;
    return hes_thp_read(&g.bus) && g.parse(g.bus.rx+8,g.bus.frameBytes,out,count);
}
bool decode(void *ctx,const uint8_t *p,unsigned n,HesFinger *out,unsigned *count){
    auto &g=*static_cast<hes::Goodix *>(ctx);
    if(!decodeRaw(ctx,p,n,out,count))return false;
    if(g.stabilize)g.qualify(out,count);
    return true;
}
bool skipOverflow(void *ctx){
    auto &g=*static_cast<hes::Goodix *>(ctx);
    if(g.lastDecode!=hes::Goodix::BadPoints)return false;
    hes::countTouch(hes::TouchCount::BadPoints);
    // Overflow is detected after both checksums, before ID matching. Spend
    // the same one-scan allowance as a blank. Never publish the noisy matrix
    // or replay an old coordinate. Another miss must release the contact.
    if(!g.stabilize || !g.threshold || g.threshold>65535 || g.warm()!=8 ||
       g.active!=1 || g.missing || g.candidates ||
       g.prior[0].id>=10 || g.confirmed!=(1u<<g.prior[0].id))return false;
    g.missing=g.confirmed;
#ifdef HES_DRAG_GUARD
    g.drag.clear(); // An overflow still exhausts the ordinary single miss.
#endif
    g.decoded=0;
    g.anchor=g.cells;
    return true;
}
// Bounded insertion sort, at most 72 signed deltas. Avoid averaging
// opposite polarities in a foreground cluster.
int median(int *line,unsigned n){
    for(unsigned i=1;i<n;i++){
        int v=line[i];unsigned j=i;
        while(j && line[j-1]>v){line[j]=line[j-1];--j;}
        line[j]=v;
    }
    return (line[n/2-1]+line[n/2])/2;
}
}
void hes::Goodix::qualify(HesFinger *out,unsigned *count){
    decoded=*count;
    unsigned seen=0,next=0,written=0;
#ifdef HES_TOUCH_STABILITY
    // A candidate disappearing or jumping before confirmation is evidence
    // of scatter. Count at most one such incident per scan, even at ten IDs.
    unsigned continued=0,near=0;
    for(unsigned i=0;i<decoded;++i){
        const auto &f=out[i],&prev=tracks[f.id];
        const int dx=int(f.x)-int(prev.x),dy=int(f.y)-int(prev.y);
        if(dx>=-1536 && dx<=1536 && dy>=-1536 && dy<=1536)continued|=1u<<f.id;
        if(dx>=-768 && dx<=768 && dy>=-768 && dy<=768)near|=1u<<f.id;
    }
    const bool interrupted=(candidates & (~continued | (strictPending & ~near)))!=0;
    churn=(churn<<1)|unsigned(interrupted);
    const int countChurn=__builtin_popcount(churn);
    observeStability(Scans);
    if(interrupted)observeStability(Churn);
    bool scatter=false;
#ifdef HES_TOUCH_TRACK
    // At ~150 scans/s isolated ghosts can arrive 10 times/s and never
    // reach eight interruptions in 32 scans. Measure elapsed time too.
    if(interrupted && drag.now){
        if(!drag.scatterStart || drag.now<drag.scatterStart ||
           drag.now-drag.scatterStart>500000000ull){
            drag.scatterStart=drag.now;drag.scatter=0;
        }
        if(++drag.scatter>=3 || drag.now<drag.strictUntil)
            drag.strictUntil=drag.now+1000000000ull;
    }
    scatter=drag.now && drag.now<drag.strictUntil;
#endif
    if(!noisy && (countChurn>=8 || scatter)){
        noisy=true;
        observeStability(Enter);
    }else if(countChurn<=2 && !scatter)noisy=false;
    if(noisy)observeStability(Strict);
#endif
    for(unsigned i=0;i<decoded;++i){
        const auto f=out[i];
        const unsigned bit=1u<<f.id;
        seen|=bit;
#ifdef HES_TOUCH_STABILITY
        bool adjacent=(candidates & continued & bit)!=0;
        if(!(confirmed&bit)){
            auto &run=scans[f.id];
            // Don't shorten an in-progress confirmation as churn subsides.
            // A blank can bridge a held finger but cannot advance a press.
#ifdef HES_AFE_PAIR
            if(selfCap.wide)strictPending|=bit;
#endif
            if(noisy)strictPending|=bit;
            if((strictPending&bit) && !(near&bit))adjacent=false;
            if(!adjacent && (candidates&bit) && run>=2)observeStability(Interrupted);
            run=adjacent?uint8_t(run+1):1;
#ifdef HES_AFE_PAIR
            if(adjacent && run<3)adjacent=false;
#endif
            if((strictPending&bit) && adjacent){
                adjacent=run>=5;
                observeStability(adjacent?Admitted:Postponed);
            }
        }
        if((confirmed&bit) || adjacent){
#else
        const auto &prev=tracks[f.id];
        int dx=int(f.x)-int(prev.x),dy=int(f.y)-int(prev.y);
        if((confirmed&bit) || ((candidates&bit) && dx>=-1536 && dx<=1536 &&
                               dy>=-1536 && dy<=1536)){
#endif
            next|=bit;out[written++]=f;
        }
        tracks[f.id]=f;
    }
#ifdef HES_TOUCH_STABILITY
    strictPending&=seen & ~next;
    for(unsigned i=0;i<10;i++)if(!(seen&(1u<<i))){
        if((candidates&(1u<<i)) && scans[i]>=2)observeStability(Interrupted);
        scans[i]=0;
    }
#endif
    // Reserve the previous ID during one missing scan. A full bank of
    // fresh observations takes priority over a stale track.
    unsigned hold=confirmed & ~seen & ~missing;
#ifdef HES_DRAG_GUARD
#ifdef HES_TOUCH_TRACK
    if(written>drag.peak)drag.peak=written;
    // A provisional satellite must not restart the established track.
    if(written==1 && next==confirmed){
        drag.deferred=false;
#else
    if(decoded==1 && written==1 && next==confirmed && !candidates){
#endif
        drag.observe(out[0]);
    }else if(!decoded && !candidates && drag.run>=4 && drag.moving &&
             confirmed==(1u<<drag.origin.id) && warm()==8 && drag.timely() &&
             drag.blanks<3 && (!missing || drag.blanks)){
        hold=confirmed;
        bus.holdDrag=true;
#ifdef HES_TOUCH_TRACK
        if(drag.following){bus.holdDrag=false;drag.following=false;}
#endif
        if(++drag.blanks==2)++drag.extended;
    }else{
        if(drag.blanks>1)++drag.expired;
        drag.clear();
    }
#endif
    missing=0;
    for(unsigned i=0;i<10 && active<10;i++)if(hold&(1u<<i)){
        prior[active++]=tracks[i];
        out[written++]=tracks[i];
        missing|=1u<<i;
    }
    candidates=seen & ~next;
    confirmed=next|missing;
    *count=written;
}
bool hes::Goodix::configure(geni_spi *spi){
    identity=NoTransfer;
    if(!spi || !threshold || threshold>65535)return false;
    bus.spi=spi;bus.frameAddress=address;bus.decode=decode;bus.context=this;
    reset();
    bus.requiredBytes=largerFrame;
    return true;
}
hes::Goodix::Identity hes::Goodix::identify(){
    // Type 6 touch_driver_communication_check reads a 28-byte version
    // record. Never select a layout using a partial or failed transfer.
    identity=NoTransfer;
    if(!bus.readAt(versionAddress,28))return NoTransfer;
    const auto *p=bus.rx+8;
    unsigned sum=0;
    for(unsigned i=0;i<26;i++)sum+=p[i];
    unsigned check=le(p+26);
    if(!sum && !check)return AllZero;
    if(sum==26*255 && check==65535)return AllOnes;
    if(!sum || sum!=check)return BadChecksum;
    bus.frameAddress=p[6]==2?alternateAddress:address;
    reset();
    identity=bus.frameAddress==alternateAddress?Alternate:Standard;
    return identity;
}
namespace {
using Panel=hes::Goodix;
using Start=Panel::Start;
constexpr uint32_t infoAddress=0x10070;
constexpr uint32_t standardCommand=0x10174,alternateCommand=0x10274;
unsigned le32(const uint8_t *p){return le(p)|(le(p+2)<<16);}

// Stock 117 libafehalTHESCI1500 init_fw_info. Only consume the fields
// needed to validate the known type-6 register pair. Never send to an
// address supplied by the descriptor itself.
Start::Status readInfo(hes::ThpSession &bus,uint32_t command,Start &s){
    if(!bus.readAt(infoAddress,2))return Start::InfoRead;
    const uint8_t *p=bus.rx+8;
    const unsigned n=le(p);
    if(n<14 || n>1024)return Start::InfoLength;
    if(!bus.readAt(infoAddress,n))return Start::InfoRead;
    if(le(p)!=n)return Start::InfoLength;
    const unsigned end=n-2;
    unsigned sum=0;
    for(unsigned i=0;i<end;++i)sum+=p[i];
    if(uint16_t(sum)!=le(p+end))return Start::InfoChecksum;
    const uint8_t *cmd=nullptr,*frame=nullptr;
    s.layout=p[3]==2?2:1;
    if(s.layout==2){
        for(unsigned off=12;off<end;){
            if(end-off<4)return Start::InfoLayout;
            unsigned header=le32(p+off),size=header&255;
            if(size<4 || size>end-off)return Start::InfoLayout;
            switch(header>>20){
                case 0x78:
                    if(cmd || size<10)return Start::InfoLayout;
                    cmd=p+off+4;
                    break;
                case 0xa0:
                    if(frame || size<8)return Start::InfoLayout;
                    frame=p+off+4;
                    break;
            }
            off+=size;
        }
    }else{
        unsigned off=0x20;
        constexpr unsigned limits[]={8,5,0,0,6};
        for(unsigned limit:limits){
            if(off>=end)return Start::InfoLayout;
            const unsigned count=p[off++];
            if(count>limit || 2*count>end-off)return Start::InfoLayout;
            off+=2*count;
        }
        if(end-off<28)return Start::InfoLayout;
        cmd=p+off;
        frame=cmd+24;
    }
    if(!cmd || !frame)return Start::InfoLayout;
    if(le32(cmd)!=command || le(cmd+4)<16 || le32(frame)!=bus.frameAddress)return Start::Mismatch;
    return Start::Reporting;
}

bool sendMode(hes::ThpSession &bus,uint32_t command,uint8_t op,Start &s){
    // vendor_open_project and vendor_afe_start use a 16-byte mailbox.
    // The duplex transport discards MISO during the 21-byte write.
    const unsigned value=op==0xa5?0:1;
    s.opcode=op;
    for(unsigned attempt=0;attempt<5;attempt++){
        s.ack=0;
        s.status=Start::CommandIO;
        bus.tx[0]=0xf0;
        for(unsigned i=0;i<4;i++)bus.tx[i+1]=uint8_t(command>>(24-i*8));
        auto *m=bus.tx+5;
        __builtin_memset(m,0,16);
        m[2]=8;m[3]=op;m[4]=value;m[8]=8+op+value;
        if(!bus.transfer(21))return false;
        for(unsigned poll=0;poll<5;poll++){
            if(!bus.readAt(command,16))return false;
            const auto *r=bus.rx+8;
            s.ack=r[1];
            if(s.ack==0x80 && r[3]==op && r[4]==value){
                hes_goodix_sleep(1);
                return true;
            }
            if(s.ack==0 || s.ack==2){
                hes_goodix_sleep(s.ack==0?2:10);
                continue;
            }
            // Refused or stale response. Reissue rather than accepting
            // an earlier command's success byte.
            hes_goodix_sleep(s.ack==3?10:1);
            break;
        }
    }
    s.status=Start::CommandAck;
    return false;
}
}
extern "C" bool hes_goodix_start_frames(hes::Goodix *panel,hes::Goodix::Start *result){
    if(!result)return false;
    auto &s=*result;
    s={};
    if(!panel)return false;
    auto &bus=panel->bus;
    uint32_t command;
    if(panel->identity==Panel::Standard && bus.frameAddress==Panel::address)command=standardCommand;
    else if(panel->identity==Panel::Alternate && bus.frameAddress==Panel::alternateAddress)command=alternateCommand;
    else return false;
    for(unsigned i=0;i<3;i++){
        s.status=readInfo(bus,command,s);
        if(s.status==Start::Reporting)break;
        if(s.status==Start::Mismatch || s.status==Start::InfoLayout || i==2)return false;
        if(s.status==Start::InfoRead)hes_goodix_sleep(5);
        if(s.status==Start::InfoChecksum)hes_goodix_sleep(20);
    }
    bool tuned=sendMode(bus,command,0xb5,s); // CMD_FREQ_SCAN_MT
    if(!tuned && s.status==Start::CommandIO)return false;
    hes_goodix_sleep(200);
    if(!sendMode(bus,command,0xa5,s) ||       // CMD_SWITCH_INT_PIN
       !sendMode(bus,command,0x90,s))return false; // CMD_RAWDATA
    hes_goodix_sleep(10);
    s.status=tuned?Start::Reporting:Start::ReportingNoTune;
    return true;
}
hes::Goodix::FrameStatus hes::Goodix::headerStatus() const {
    return inspect(bus.rx+8);
}
void hes::Goodix::remember(){
    __builtin_memcpy(lastHeader,bus.rx+8,sizeof(lastHeader));
}
hes::Goodix::Probe hes::Goodix::probe(){
    // Use the THESCI1500 32-byte probe at the selected frame address.
    const unsigned saved=bus.frameBytes;
    bus.frameBytes=32;
    bool ok=hes_thp_read(&bus);
    bus.frameBytes=saved;
    if(!ok)return SpiError;
    const auto *p=bus.rx+8;
    const unsigned length=checkedLength(p,32);
    if(!length)return Invalid;
    if(!__builtin_memcmp(p,lastHeader,sizeof(lastHeader)))return Unchanged;
    bus.frameBytes=length;
    return Changed;
}
#ifdef HES_AFE_AUDIT
void hes::Goodix::Afe::observe(const uint8_t *p,const uint8_t *matrix,unsigned type){
    // unpack() has checked the two checksums and every block boundary.
    const uint8_t *line=nullptr;
    unsigned lineType=0;
    blocks=p[10];layout=mutualBytes=selfBytes=0;
    for(unsigned i=0,off=16;i<blocks;i++){
        unsigned bytes=le(p+off),id=le(p+off+2);
        if(id<32)layout|=1u<<id;
        if(id==10 || id==11)mutualBytes=bytes;
        if(id==20 || id==21){
            selfBytes=bytes;lineType=id;
            line=bytes>=14+2*(cols+rows)?p+off+14:nullptr;
            if(!line)++shortSelf;
        }
        off+=bytes;
    }
    ++frames;
    if(!matrix || !line)++absent;
    else ++paired;
    if(matrix){
        unsigned &n=warm[type-10];
        for(unsigned x=0;x<cols;x++)for(unsigned y=0;y<rows;y++){
            unsigned v=le(matrix+2*(x*rows+y));
            unsigned &sum=sums[type-10][y*cols+x];
            if(n<32)sum+=v;
            mutual.observe(v,n<32?v:sum/32);
        }
        if(n<32)++n;
    }
    if(line){
        unsigned &n=warm[lineType-20+2];
        for(unsigned k=0;k<cols+rows;k++){
            unsigned v=le(line+2*k);
            unsigned &sum=lines[lineType-20][k];
            if(n<32)sum+=v;
            self.observe(v,n<32?v:sum/32);
        }
        if(n<32)++n;
    }
}
#endif
#ifdef HES_AFE_PAIR
// The original HAL puts the last type 20/21 block at AFE +0x20.
// Call only after unpack() validates the full packet and block lengths.
bool hes::Goodix::SelfCap::update(const uint8_t *p,bool haveMatrix){
    const uint8_t *line=nullptr;
    bank=0;
    local=wide=false;
    for(unsigned i=0,off=16;i<p[10];i++){
        unsigned bytes=le(p+off),id=le(p+off+2);
        if(id==20 || id==21){
            bank=id-20;
            line=bytes>=14+2*(cols+rows)?p+off+14:nullptr;
        }
        off+=bytes;
    }
    if(!line || !haveMatrix){interrupt();++absent;return false;}
    ++paired;
    auto &n=warm[bank];
    auto &base=baseline[bank];
    int delta[cols+rows];
    for(unsigned k=0;k<cols+rows;k++){
        int v=int(le(line+2*k));
        samples[bank][k]=uint16_t(v);
        if(n<8)base[k]+=(v*256-base[k])/int(n+1);
        delta[k]=v-base[k]/256;
    }
    if(n<8){++n;return true;}
    // HES policy. Remove common-mode drift without assuming channel order.
    // Self activity alone can never create a contact or keep a lift down.
    int bias=median(delta,cols+rows);
    unsigned changed=0;
    for(unsigned k=0;k<cols+rows;k++){
        int raw=int(le(line+2*k))-base[k]/256;
        int d=raw-bias;
        if(d>300 || d< -300)++changed;
        else base[k]+=raw*4;
    }
    wide=changed>24 || bias>1200 || bias< -1200;
    local=!wide && changed>=2;
    localized+=local;broad+=wide;
    return true;
}
#endif
bool hes::Goodix::parse(const uint8_t *p,unsigned n,HesFinger *out,unsigned *count){
    const uint8_t *matrix=nullptr;
    unsigned next=0,type=0,matrices=0;
    lastDecode=BadPoints;
    if(!out || !count || !threshold || threshold>65535)return false;
    lastDecode=unpack(p,n,matrix,type,next,matrices);
    if(lastDecode!=ValidHeader)return false;
    bus.frameBytes=next;
    kind=type;matrixCount=matrices;
#ifdef HES_AFE_PAIR
#ifdef HES_TOUCH_QUIET_START
    // Keep validating packets and tracking their lengths while dark.
    // Electrical offsets with DBV=0 must not train either lit reference.
    if(wake.dark){clearTracks();*count=0;return true;}
#endif
    if(!selfCap.update(p,matrix!=nullptr)){
#ifdef HES_TOUCH_QUIET_START
        wake.interrupt();
#endif
        active=*count=0;
        return true;
    }
#endif
#ifdef HES_AFE_AUDIT
    afe.observe(p,matrix,type);
    active=*count=0;
    return true;
#endif
    if(!matrix){active=0;*count=0;return true;}
    auto &ref=reference[type-10];
    auto &baseline=ref.baseline;
    auto &warm=ref.warm;
    auto &noise=ref.noise;
    if(warm>=8 && autoSensitivity && ref.limit)threshold=ref.limit;
    int rowBias[rows]{},colBias[cols]{};
    if(stabilize && warm>=8){
        int line[rows];
        auto delta=[&](unsigned y,unsigned x){
            unsigned i=y*cols+x;
            return int(le(matrix+2*(transpose?x*rows+y:i)))-baseline[i]/256;
        };
        for(unsigned y=0;y<rows;y++){
            for(unsigned x=0;x<cols;x++)line[x]=delta(y,x);
            rowBias[y]=median(line,cols);
        }
        for(unsigned x=0;x<cols;x++){
            for(unsigned y=0;y<rows;y++)line[y]=delta(y,x)-rowBias[y];
            colBias[x]=median(line,rows);
        }
    }
#ifdef HES_TOUCH_QUIET_START
    const bool eligible=stabilize && autoSensitivity && warm==8;
    const bool learn=eligible && quiet.learning()
#ifdef HES_AFE_PAIR
        && !wake.waiting
#endif
        ;
    auto &band=quiet.band[type-10];
    const bool evaluate=eligible && quiet.complete() && band.used;
    bool rawSeed=false,positive=false,negativeSeed=false;
    unsigned posArea=0,negArea=0,healNeg=0,healAbs=0;
    const unsigned palmDelta=threshold*2,healDelta=threshold*4;
#endif
    // Establish a quiet reference, then follow slow drift outside touch regions.
    for(unsigned i=0;i<cells;i++){
        unsigned index=transpose?(i%cols)*rows+i/cols:i;
        int sample=int(le(matrix+2*index));
        if(warm<8){
            if(!warm)baseline[i]=sample*256;
            else {
                int d=sample-baseline[i]/256;
                unsigned mag=unsigned(d<0?-d:d);
                if(mag>noise)noise=mag;
                baseline[i]+=(sample*256-baseline[i])/int(warm+1);
            }
            continue;
        }
#ifdef HES_TOUCH_QUIET_START
        // Sheng's frame-level area/heal counters use raw matrix minus
        // reference, before row/column median removal would cancel a
        // panel-wide common-mode excursion.
        const int rawDiff=sample-baseline[i]/256;
        const unsigned rawMag=unsigned(rawDiff<0?-rawDiff:rawDiff);
        if(rawDiff>=int(palmDelta))++posArea;
        if(rawDiff<=-int(palmDelta))++negArea;
        if(rawDiff<=-int(healDelta))++healNeg;
        if(rawMag>=healDelta)++healAbs;
#endif
        sample-=rowBias[i/cols]+colBias[i%cols];
        int diff=sample-baseline[i]/256;
        unsigned mag=unsigned(diff<0?-diff:diff);
        negative[i]=diff<0;
#ifdef HES_TOUCH_QUIET_START
        if(learn){
            band.learn(quiet.scans/QuietStart::half,i,diff<0,mag);
            continue;
        }
        if(evaluate){
            rawSeed|=mag>=threshold;
            const unsigned residual=band.excess(i,diff<0,mag,threshold/2);
            positive|=diff>0 && residual>=threshold;
            negativeSeed|=diff<0 && residual>=threshold;
            if(residual!=mag){
                // Keep the original baseline here. Moving it toward a masked
                // offset would create an opposite-sign ghost when it ceases.
                signal[i]=residual>threshold/2?(residual>65535?65535:residual):0;
                continue;
            }
        }
#endif
        signal[i]=mag>threshold/2?(mag>65535?65535:mag):0;
        // Once periodic Sheng-style reference following is active, do not
        // also pull the baseline back toward empty samples every scan.
#ifdef HES_TOUCH_QUIET_START
        if(!signal[i] && !quiet.complete())baseline[i]+=(sample*256-baseline[i])/64;
#else
        if(!signal[i])baseline[i]+=(sample*256-baseline[i])/64;
#endif
    }
    if(warm<8){
        if(++warm==8 && autoSensitivity){
#ifdef HES_AFE_PAIR
            // Stable admission floor in corrected matrix units. Do not
            // amplify an isolated boot outlier into a panel-wide limit.
            unsigned limit=600;
#else
            unsigned limit=noise*3;
#endif
            threshold=ref.limit=limit<128?128:limit>1500?1500:limit;
        }
        active=*count=0;return true;
    }
#ifdef HES_TOUCH_QUIET_START
    // Frame-level palm / common-mode rejection and sustained drift rebuild
    // from ShengNovatekTouch. Clear tracks so a suppressed burst cannot
    // leave a held contact, and keep quiet calibration intact unless the
    // reference itself is being rebuilt.
    {
        auto &g=guard;
        // Sheng checks sustained drift before frame-level palm rejection,
        // otherwise a panel-wide excursion would stay in the palm path.
        const bool drift=(healNeg>=FrameGuard::healNegNodes ||
                          healAbs>=FrameGuard::healAbsNodes);
        const bool palm=(posArea>=FrameGuard::palmAreaL1) ||
            (posArea>=FrameGuard::palmAreaL2 && negArea>=FrameGuard::palmNegArea) ||
            (posArea+negArea>=FrameGuard::palmPosNegSum &&
             negArea>=FrameGuard::palmNegArea/2);
#ifdef HES_AFE_PAIR
        // Raw palm rejection can latch forever after DBV changes. A
        // uniform +1500 offset trips palm at 1200, but never the 2400
        // rebuild threshold. Require the independent self channels and
        // the corrected mutual matrix to agree before moving a reference.
        // Match the decoder's four-connected, same-polarity rule. A
        // single noisy electrode cannot hold the release gate forever.
        bool cluster=false;
        if(!learn && (wake.waiting || palm || drift || selfCap.local || selfCap.wide)){
            for(unsigned i=0;i<cells && !cluster;i++){
                if(signal[i]<threshold)continue;
                auto joins=[&](unsigned j){return signal[j] && negative[i]==negative[j];};
                cluster=(i%cols && joins(i-1)) || (i%cols+1<cols && joins(i+1)) ||
                        (i>=cols && joins(i-cols)) || (i+cols<cells && joins(i+cols));
            }
        }
        const bool mutualQuiet=eligible && !learn && !cluster && !active && !confirmed && !candidates;
        selfCap.follow(mutualQuiet);
        const bool vacant=mutualQuiet && !selfCap.local && !selfCap.wide;
        if(!vacant)wake.common[0]=wake.common[1]=0;
        auto &same=wake.common[type-10];
        if(!palm && !drift)same=0;
        if(palm || drift)++wake.blocked;
        if(vacant && (palm || drift) && ++same>=16){
            // Translate only the median common mode. Never copy a raw
            // contact image into the baseline. Keep the learned noise band.
            for(unsigned i=0;i<cells;++i){
                const int v=baseline[i]+256*(rowBias[i/cols]+colBias[i%cols]);
                baseline[i]=v<0?0:v>65535*256?65535*256:v;
            }
            ++wake.rebases;wake.waiting=true;wake.interrupt();
            g.reset();clearTracks();*count=0;return true;
        }
        if(wake.waiting && (cluster || palm || drift))wake.quiet=0;
        // Let the existing sustained-drift handler run for nonuniform
        // excursions. Self lines by themselves cannot hold a finger down.
        if(wake.waiting && !drift){
            if(!cluster && !palm && ++wake.quiet>=4){wake.waiting=false;wake.quiet=0;}
            clearTracks();*count=0;return true;
        }
#endif
        if(drift){
            if(++g.abnormal>=FrameGuard::healFrames){
                ref.warm=ref.noise=ref.limit=0;
#ifdef HES_AFE_PAIR
                selfCap.reset();
#endif
                quiet.discard(unsigned(type-10));
                g.reset();clearTracks();active=*count=0;return true;
            }
        }else g.abnormal=0;
#ifdef HES_AFE_PAIR
        if(wake.waiting){clearTracks();*count=0;return true;}
#endif
        if(palm){
#ifdef HES_DRAG_GUARD
            if(confirmed)++drag.palm;
#ifdef HES_TOUCH_TRACK
            // A raw common-mode excursion may vanish after row/column
            // correction. Quarantine one such scan without emitting a point.
            if(!drift && !g.retain && !drag.deferred && !drag.blanks &&
               drag.run>=4 && drag.moving && drag.timely() && !candidates &&
               confirmed==(1u<<drag.origin.id)){
                unsigned residual=0;
                for(unsigned k=0;k<cells;k++)residual+=signal[k]>=threshold;
                if(residual<=8){
                    drag.deferred=true;++drag.common;
                    g.quiet[0]=g.quiet[1]=0;
                    active=*count=0;return true;
                }
            }
#endif
#endif
            g.retain=FrameGuard::palmRetain;g.quiet[0]=g.quiet[1]=0;
            clearTracks();active=*count=0;return true;
        }
        if(g.retain){
            --g.retain;g.quiet[0]=g.quiet[1]=0;
            clearTracks();active=*count=0;return true;
        }
    }
    if(learn){
        band.used=true;
        ++quiet.scans;
        countQuiet(Training);
        active=*count=0;
        return true;
    }
    if(evaluate){
        countQuiet(Evaluated);
        if(rawSeed)countQuiet(RawSeed);
        if(rawSeed && !positive && !negativeSeed)countQuiet(Cleared);
        if(positive)countQuiet(Positive);
        if(negativeSeed)countQuiet(Negative);
    }
#endif
    // Four-connected components and signal-weighted centroids.
    unsigned used=0,old=0,num=0,seed=cells;
#ifdef HES_TOUCH_TRACK
    bool strongSeed=false;
#endif
    for(unsigned i=0;i<cells;i++){
        if(signal[i]<threshold)continue;
#ifdef HES_TOUCH_TRACK
        strongSeed=true;
#endif
        unsigned start=0,stop=0;
        uint64_t sx=0,sy=0,total=0;
        auto add=[&](unsigned k){
            unsigned weight=signal[k];
            // Keep both polarities eligible, but never join opposite
            // excursions into a single contact across a noise edge.
            if(!weight || negative[k]!=negative[i])return;
            signal[k]=0;
            queue[stop++]=uint16_t(k);
            sx+=weight*(2*(k%cols)+1);sy+=weight*(2*(k/cols)+1);total+=weight;
        };
        add(i);
        while(start<stop){
            unsigned k=queue[start++];
            if(k%cols)add(k-1);
            if(k%cols+1<cols)add(k+1);
            if(k>=cols)add(k-cols);
            if(k+cols<cells)add(k+cols);
        }
        if(stop>48 || stop<2)continue;
#ifdef HES_AFE_PAIR
        // A change on the self lines can corroborate a compact peak.
        // With flat lines require at least three mutual nodes. This
        // distinction is HES policy, not an inferred vendor constant.
        if(stop==2 && !selfCap.local && !confirmed)continue;
#endif
        if(num>=10 || num>=*count){lastDecode=BadPoints;return false;}
        unsigned x=unsigned(sx*(maxX+1)/(2*cols*total));
        unsigned y=unsigned(sy*(maxY+1)/(2*rows*total));
        seed=i;
        out[num++]={10,x,y};
    }
    // Bridge one weak single-finger scan only at the last strong seed.
    // A blank scan, polarity reversal or second weak scan releases immediately.
    unsigned a=anchor;
    anchor=num==1?seed:cells;
    if(num==1)anchorNegative=negative[seed];
    if(!stabilize && !num && active==1 && a<cells && *count && signal[a]*4u>=threshold*3u &&
       negative[a]==anchorNegative){
        auto adjacent=[&](unsigned k){return signal[k] && negative[k]==anchorNegative;};
        if((a%cols && adjacent(a-1)) || (a%cols+1<cols && adjacent(a+1)) ||
           (a>=cols && adjacent(a-cols)) || (a+cols<cells && adjacent(a+cols))){
            out[0]=prior[0];
            *count=1;
            return true;
        }
    }
#ifdef HES_TOUCH_TRACK
    // Sheng uses lower continuation than admission thresholds (220/300).
    // Only follow one compact same-sign pair near a moving strong point.
    // Treat weak evidence as a held scan, never a new press or a new clock.
    if(!strongSeed && !num && !drag.deferred && !drag.blanks && drag.run>=4 && drag.moving && drag.timely()
       && !candidates && confirmed==(1u<<drag.origin.id) && active==1 && *count){
        unsigned hits=0,first=cells,second=cells;
        for(unsigned k=0;k<cells;k++)if(signal[k]){
            if(++hits==1)first=k;
            else if(hits==2)second=k;
            else break;
        }
        if(hits==2 && negative[first]==anchorNegative && negative[second]==anchorNegative &&
           (second==first+cols || (second==first+1 && second/cols==first/cols)) &&
           (signal[first]*300u>=threshold*220u || signal[second]*300u>=threshold*220u)){
            HesFinger p={prior[0].id,(first%cols+second%cols+1)*(maxX+1)/(2*cols),
                         (first/cols+second/cols+1)*(maxY+1)/(2*rows)};
            orientation.apply(p);
            if(Drag::close(p,prior[0],80) && drag.blanks<3){
                ++drag.weak;drag.following=true;
                tracks[p.id]=p;
            }
        }
    }
#endif
    orientation.observe(out,num);
    for(unsigned i=0;i<num;i++)orientation.apply(out[i]);
#ifdef HES_DRAG_GUARD
    if((drag.blanks>1
#ifdef HES_TOUCH_TRACK
        || drag.deferred
#endif
        ) && num && (!drag.timely() || num!=1 ||
       !Drag::close(out[0],tracks[drag.origin.id],144))){
        // A remote recontact or a second finger must qualify from scratch.
        ++drag.split;
        clearTracks();
    }
#endif
    // Match the closest pair first so scan order changes don't swap IDs.
    for(;;){
        uint64_t best=uint64_t(16*220)*(16*220);
        unsigned pick=10,slot=10;
        for(unsigned i=0;i<num;i++)if(out[i].id==10){
            for(unsigned j=0;j<active;j++)if(!(old&(1u<<j))){
                int64_t dx=int64_t(out[i].x)-prior[j].x,dy=int64_t(out[i].y)-prior[j].y;
                uint64_t dist=uint64_t(dx*dx+dy*dy);
                if(dist<best){best=dist;pick=i;slot=j;}
            }
        }
        if(pick==10)break;
        out[pick].id=prior[slot].id;
        old|=1u<<slot;used|=1u<<out[pick].id;
    }
    unsigned last=0;
    for(unsigned j=0;j<active;j++)last|=1u<<prior[j].id;
    for(unsigned i=0;i<num;i++){
        if(out[i].id==10){
            unsigned avail=0x3ffu & ~used;
            out[i].id=__builtin_ctz((avail&~last)?avail&~last:avail);
            used|=1u<<out[i].id;
        }
        prior[i]=out[i];
    }
    active=*count=num;
#ifdef HES_TOUCH_QUIET_START
    // Follow slow background drift every N quiet scans, skipping large
    // negative excursions so a sudden interference patch cannot become the
    // new reference (NVT_REFERENCE_INTERVAL / NVT_REFERENCE_RATE).
    // Sheng gates this on peak_active (a decoded contact or palm), not on
    // any raw node crossing threshold: on the real panel rawSeed is set on
    // virtually every resting frame and would otherwise block every update.
    unsigned &quietScans=guard.quiet[type-10];
    if(num || active)quietScans=0;
    else if(quiet.complete() && ++quietScans>=FrameGuard::referenceInterval){
        quietScans=0;
        const int negLimit=-int(healDelta);
        auto &band=quiet.band[type-10];
        for(unsigned i=0;i<cells;i++){
            const unsigned index=transpose?(i%cols)*rows+i/cols:i;
            const int sample=int(le(matrix+2*index))-rowBias[i/cols]-colBias[i%cols];
            const int diff=sample-baseline[i]/256;
            if(diff<negLimit)continue;
            int step=diff/int(FrameGuard::referenceRate);
            if(!step)step=diff>0?1:(diff<0?-1:0);
            // Cells already covered by a learned QuietStart band must not
            // have their baseline dragged inside that band: if the offset
            // later ceases, the stale band would turn it into an opposite
            // polarity ghost. Follow only the excess outside the band.
            const bool neg=diff<0;
            const unsigned a=band.peak[0][neg][i],b=band.peak[1][neg][i];
            const unsigned repeat=a<b?a:b;
            if(repeat>threshold/2){
                const unsigned mag=unsigned(diff<0?-diff:diff);
                if(mag<=repeat)continue;
                const unsigned excess=mag-repeat;
                const int magStep=step<0?-step:step;
                if(step && unsigned(magStep)>excess)
                    step=diff<0?-int(excess):int(excess);
            }
            baseline[i]+=step*256;
        }
    }
#endif
    return true;
}
extern "C" bool hes_goodix_irq(hes::Goodix *g){
    if(!g || g->bus.context!=g)return false;
    const bool ready=g->warm()==8;
    g->checksumRetry=false;
    if(g->bus.processFrame(skipOverflow)){
        // A missing track bridged by qualify() still produces an active frame.
        if(g->stabilize && g->decoded && !g->confirmed)
            hes::countTouch(hes::TouchCount::Unconfirmed);
        g->remember();
        return true;
    }
    // Unhandled failures cancel contacts. A cluster overflow follows a checksummed
    // matrix, so its own type can identify a ready reference even after
    // reset cleared kind on the previous rejection. Relearning a held
    // finger as background produces a false contact on release.
    const bool overflow=g->lastDecode==hes::Goodix::BadPoints && g->warm()==8;
    g->reset(g->bus.failure==hes::ThpSession::Decode &&
             (overflow || (ready && g->lastDecode==hes::Goodix::BadBodySum)));
    return false;
}
