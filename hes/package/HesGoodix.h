#pragma once
#include "HesThp.h"
#include "HesTouchCalibration.h"
namespace hes {
// THESCI1500. Keep per-device state off the kernel stack.
struct Goodix {
    static constexpr unsigned cols=28, rows=44, cells=rows*cols;
    static constexpr unsigned address=0x1058c, initial=4500;
    static constexpr unsigned versionAddress=0x10014, alternateAddress=0x10474, alternateInitial=4096;
    ThpSession bus{};
#ifdef HES_AFE_AUDIT
    // Sensor-only profile. No raw channels, coordinates or identifiers
    // leave the driver. Keep independent references for each block type.
    struct Afe {
        struct Range {
            unsigned low=65535,high=0,fall=0,rise=0;
            void observe(unsigned v,unsigned base){
                if(v<low)low=v;
                if(v>high)high=v;
                if(v<base && base-v>fall)fall=base-v;
                if(v>base && v-base>rise)rise=v-base;
            }
        } mutual{},self{};
        unsigned sums[2][cells]{},lines[2][cols+rows]{},warm[4]{};
        unsigned frames=0,paired=0,absent=0,shortSelf=0,layout=0,blocks=0;
        unsigned mutualBytes=0,selfBytes=0;
        void observe(const uint8_t *,const uint8_t *,unsigned);
    } afe{};
#endif
#ifdef HES_AFE_PAIR
#ifdef HES_AFE_AUDIT
#error "The input-only audit and interactive mode are mutually exclusive"
#endif
    struct SelfCap {
        int32_t baseline[2][cols+rows]{};
        unsigned warm[2]{},paired=0,absent=0,localized=0,broad=0;
        bool local=false,wide=false;
        unsigned bank=0,stable[2]{},relearned=0;
        uint16_t samples[2][cols+rows]{};
        void interrupt(){stable[0]=stable[1]=0;}
        void reset(){warm[0]=warm[1]=0;interrupt();local=wide=false;}
        // A stationary, non-uniform bias can lock out the common-mode
        // recovery gate. Learn only after independent mutual quiet, and
        // only on this bank. A real cluster or missing pair restarts it.
        void follow(bool vacant){
            if(!vacant){interrupt();return;}
            auto &n=stable[bank];
            if(warm[bank]<8 || (!local && !wide)){n=0;return;}
            if(n<32){++n;return;}
            for(unsigned k=0;k<cols+rows;k++){
                int &v=baseline[bank][k];
                const int d=int(samples[bank][k])*256-v;
                constexpr int step=32*256;
                v+=d>step?step:d< -step?-step:d;
            }
            ++relearned;
        }
        bool update(const uint8_t *,bool);
    } selfCap{};
#endif
    struct Reference {
        int32_t baseline[cells]{};
        unsigned warm=0,noise=0,limit=0;
    };
    // The two packet types can have different resting levels. Keep
    // calibration per type but track contacts across the shared surface.
    Reference reference[2]{};
    uint16_t queue[cells]{};
    uint16_t signal[cells]{};
    uint8_t negative[cells]{};
    HesFinger prior[10]{};
    unsigned anchor=cells;
    bool anchorNegative=false;
    unsigned active=0, kind=0, matrixCount=0;
    // Provisional tuning, to be measured with the matching panel.
    unsigned threshold=500;
    bool transpose=true;
    Orientation orientation{};
    bool autoSensitivity=false;
    // Only a changing, checksummed header can trigger a missed-IRQ read.
    uint8_t lastHeader[16]{};
    enum Probe { SpiError, Invalid, Unchanged, Changed };
    enum Identity { NoTransfer, Standard, Alternate, AllZero, AllOnes, BadChecksum };
    // The first six values are also the short-read status on the USB trace.
    enum FrameStatus { ValidHeader, EmptyHeader, HighHeader, BadLength, BadNext,
                       BadSum, Truncated, BadBodySum, BadBlock, ShortMatrix, BadPoints };
    FrameStatus lastDecode=ValidHeader;
    Identity identity=NoTransfer;
    bool checksumRetry=false;
    // Board policy. Keep the raw decoder available for controller replay.
    bool stabilize=false;
    unsigned confirmed=0,missing=0,candidates=0,decoded=0;
    HesFinger tracks[10]{};
#ifdef HES_DRAG_GUARD
    // Extend only an established moving single finger, never a new tap.
    // The board supplies an uptime sample for each complete SPI frame.
    struct Drag {
        static constexpr uint64_t limitNs=28000000;
        uint64_t now=0,last=0;
        HesFinger origin{};
        unsigned run=0,blanks=0;
#ifdef HES_TOUCH_TRACK
        unsigned weak=0,common=0,peak=0,scatter=0;
        uint64_t scatterStart=0,strictUntil=0;
        bool deferred=false,following=false;
#endif
        bool moving=false;
        unsigned extended=0,recovered=0,expired=0,palm=0,split=0;
        void clear(){
#ifdef HES_TOUCH_TRACK
            following=deferred=false;
#endif
            last=0;run=blanks=0;moving=false;}
        bool timely() const {return last && now>last && now-last<=limitNs;}
        static bool close(const HesFinger &a,const HesFinger &b,int pixels){
            int dx=int(a.x)-int(b.x),dy=int(a.y)-int(b.y);
            return dx>=-16*pixels && dx<=16*pixels && dy>=-16*pixels && dy<=16*pixels;
        }
        void observe(const HesFinger &p){
            if(!run || p.id!=origin.id || !timely()){
                clear();origin=p;
            }
            if(blanks>1)++recovered;
            blanks=0;
            if(run<4)++run;
            moving|=!close(origin,p,6);
            last=now;
        }
    } drag{};
#endif
#ifdef HES_TOUCH_STABILITY
    // Only physical observations can extend a new contact. Preserve noise
    // history across transport cancellations, never the partial presses.
    uint32_t churn=0;
    unsigned strictPending=0;
    uint8_t scans[10]{};
    bool noisy=false;
#endif
#ifdef HES_TOUCH_QUIET_START
    // Boot-only, hands-off experiment. A large residual present as the
    // controller settles can otherwise keep its own baseline frozen forever.
    // Keep the two matrix types, polarities and observation periods separate.
    struct QuietStart {
        static constexpr unsigned half=128;
        struct Band {
            uint16_t peak[2][2][cells]{};
            bool used=false;
            void learn(unsigned period,unsigned i,bool neg,unsigned mag){
                auto &v=peak[period][neg][i];
                if(mag>v)v=uint16_t(mag>65535?65535:mag);
            }
            unsigned excess(unsigned i,bool neg,unsigned mag,unsigned floor) const {
                unsigned a=peak[0][neg][i],b=peak[1][neg][i];
                unsigned repeat=a<b?a:b;
                if(repeat<=floor)return mag;
                return mag>repeat?mag-repeat:0;
            }
        } band[2]{};
        unsigned scans=0;
        bool complete() const {return scans==2*half;}
        bool learning() const {return scans<2*half;}
        void expire(){if(learning())scans=2*half+1;}
        void discard(unsigned index);
    } quiet{};
    // ShengNovatekTouch NvtTouchCore.c frame-level suppression, scaled from
    // its 40x60 (2400-node) matrix to this 28x44 (1232-node) matrix:
    // palm/common-mode area rejection with cooldown, sustained panel-wide
    // drift rebuild, and periodic reference following on quiet scans.
    struct FrameGuard {
        static constexpr unsigned palmAreaL1=56;    // 110 * 1232/2400
        static constexpr unsigned palmAreaL2=36;    //  70 * 1232/2400
        static constexpr unsigned palmNegArea=15;   //  30 * 1232/2400
        static constexpr unsigned palmPosNegSum=62; // 120 * 1232/2400
        static constexpr unsigned palmRetain=40;    // NVT_PALM_RETAIN_FRAMES
        static constexpr unsigned healNegNodes=154; // 300 * 1232/2400
        static constexpr unsigned healAbsNodes=493; // 960 * 1232/2400
        static constexpr unsigned healFrames=60;    // NVT_HEAL_FRAMES
        static constexpr unsigned referenceInterval=10; // NVT_REFERENCE_INTERVAL
        static constexpr unsigned referenceRate=6;      // scaled for 1232 nodes / alternating matrices
        unsigned retain=0,abnormal=0,quiet[2]{};
        void reset(){retain=abnormal=quiet[0]=quiet[1]=0;}
    } guard{};
#ifdef HES_AFE_PAIR
    // The SPI worker owns this state. No calibration or touch coordinates
    // cross the display work loop. Preserve the two lit references in sleep.
    struct Wake {
        bool dark=false,waiting=false;
        unsigned quiet=0,common[2]{},rebases=0,blocked=0;
        void interrupt(){quiet=common[0]=common[1]=0;}
    } wake{};
    void panelDark(bool dark){
        if(wake.dark==dark)return;
        wake.dark=dark;wake.waiting=true;wake.interrupt();selfCap.interrupt();
        guard.reset();clearTracks();
    }
#endif
#endif
    void clearTracks(){
        confirmed=missing=candidates=decoded=active=0;anchor=cells;
#ifdef HES_DRAG_GUARD
        drag.clear();
#endif
#ifdef HES_TOUCH_STABILITY
        __builtin_memset(scans,0,sizeof(scans));
        strictPending=0;
#endif
    }
    void qualify(HesFinger *,unsigned *);
    struct Start {
        enum Status { Unidentified, InfoRead, InfoLength, InfoChecksum, InfoLayout,
                      Mismatch, CommandIO, CommandAck, Reporting, ReportingNoTune };
        unsigned status,opcode,ack,layout;
    };
    Identity identify();
    template<class Sleep> Identity detect(Sleep sleep,unsigned &attempts){
        attempts=0;
        for(;;){
            ++attempts;
            auto id=identify();
            if(id==Standard || id==Alternate || id==NoTransfer || attempts==5)return id;
            sleep(350);
        }
    }
    FrameStatus headerStatus() const;
    Probe probe();
    // qualify() bridges one missing scan. If the last valid scan was
    // empty and the controller goes quiet, don't hold until the general
    // bus timeout. Check the header before expiring the held contact.
    bool liftAfterBlank(Probe state,unsigned idleTicks) const {
        return stabilize && active && missing && !decoded && state==Unchanged && idleTicks>=12;
    }
    void remember();
    bool configure(geni_spi *);
    bool parse(const uint8_t *,unsigned,HesFinger *,unsigned *);
    unsigned warm() const {return kind?reference[kind-10].warm:0;}
    void reset(bool retainReady=false){
#if defined(HES_TOUCH_QUIET_START) && defined(HES_AFE_PAIR)
        wake.interrupt();
#endif
        clearTracks();
#ifdef HES_TOUCH_QUIET_START
        guard.reset();
#endif
        kind=matrixCount=0;
#ifdef HES_AFE_PAIR
        if(!retainReady)selfCap.reset();else selfCap.interrupt();
#endif
        if(!orientation.done)orientation={};
        bus.frameBytes=bus.frameAddress==alternateAddress?alternateInitial:initial;
        for(auto &r:reference)
            if(!retainReady || r.warm!=8){
#ifdef HES_TOUCH_QUIET_START
                quiet.discard(unsigned(&r-reference));
#endif
                r.warm=r.noise=r.limit=0;
            }
        __builtin_memset(lastHeader,0,sizeof(lastHeader));
    }
};
}
extern "C" bool hes_goodix_irq(hes::Goodix *);
extern "C" bool hes_goodix_start_frames(hes::Goodix *,hes::Goodix::Start *);
class IOService;
// Provider must route falling edges from GPIO158. The index is the
// provider's interrupt index, never the raw GPIO number. The caller owns
// the configured SPI bus, heap state, provider and serialized workloop.
extern "C" bool hes_start_goodix(hes::Goodix *,geni_spi *,IOWorkLoop *,IOService *,int);
extern "C" void hes_stop_goodix();
