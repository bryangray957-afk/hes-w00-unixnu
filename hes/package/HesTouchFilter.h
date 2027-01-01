#pragma once
#include "HesBoard.h"
#include "HesTouchPath.h"
#include "IcelandTouchNoise.h"

namespace hes {
// Single producer, after Goodix decoding and before publication. Keep HES
// coordinates for HID. Only the filter sees Iceland's 1-based IDs and 10x units.
struct TouchFilter {
    iceland_tnoise noise{};
    HesFinger previous[10]{};
    unsigned ids=0;
    uint64_t publishedNs=0;
    static constexpr uint64_t moveNs=7500000; // Iceland touch-move-ms=8, 500 us tolerance
    // An HES contact can deliver one scan every 7.25 ms. Do not turn a
    // confirmed drag into a 14.5 ms stream by discarding alternate scans.
    static constexpr uint64_t dragNs=6250000;
    static unsigned distance(unsigned a,unsigned b){return a>b?a-b:b-a;}
    // Goodix locates a contact by its weighted centre on a 28 x 44 grid.
    // A stationary finger can move that centre by several HID units per scan.
    // As in Sheng's NvtTouchCore::follow, use signed raw velocity separately
    // on each axis. HES has 16 units per panel pixel and variable scan times.
    // All state is local to one continuous, successfully published contact.
    struct Axis {
        int raw=0, speed=0, position=0; // units, units/s, units * 256
        int run=0,side=0,lastStep=0;
        bool tracking=false;
        static int magnitude(int v){return v<0?-v:v;}
        // Nine scans, newest first. The difference between two three-scan
        // centres spans six intervals. Unlike a run of strictly increasing
        // samples this keeps its sign across quantisation plateaus.
        int samples[9]{};
        unsigned valid=0;
        int glide=0;
        void remember(int v,unsigned us){
            if(us>24000 || magnitude(v-samples[0])>=7*16){
                valid=0;glide=0;
            }
            if(valid<9)++valid;
            for(unsigned i=valid-1;i;i--)samples[i]=samples[i-1];
            samples[0]=v;
        }
        int smooth(int sent,bool established){
            if(valid<9)return sent;
            const int last=samples[0]+samples[1]+samples[2];
            const int mid=samples[3]+samples[4]+samples[5];
            const int first=samples[6]+samples[7]+samples[8];
            const int trend=last-first;
            const int dir=trend>0?1:-1;
            const int ahead=((last+1)/3-sent)*dir;
            // Require two independent advances before leaving rest. A
            // back-and-forth excursion on the resting axis is not a drag.
            const bool progress=(last-mid)*dir>=6 && (mid-first)*dir>=6;
            int variation=0,largest=0,advances=0;
            for(unsigned i=1;i<9;++i){
                const int delta=(samples[i-1]-samples[i])*dir;
                variation+=magnitude(delta);
                if(magnitude(delta)>largest)largest=magnitude(delta);
                if(delta>0)++advances;
            }
            const int net=dir*(samples[0]-samples[8]);
            if(glide && (glide!=dir || magnitude(trend)<12 ||
                         (last-mid)*dir< -6 || variation>2*magnitude(trend)+48))
                glide=0;
            // Static jitter may cross the anchor from the opposite side.
            // A start must progress away from the last published centre.
            const bool away=(first-3*sent)*dir>=0 && (samples[8]-sent)*dir>=-8;
            const bool steady=away && advances>=5 && largest*2<=net &&
                ((variation<=net+2 && ahead>=12) ||
                 (ahead>=3*16 && variation*2<=net*3));
            const bool plateau=away && variation==net && advances>=2 && largest<=24 &&
                (samples[0]-sent)*dir>=3*16;
            if(!glide && progress && ahead>=4 && net>=12 &&
               (steady || plateau || (established && variation<=net*2 && largest<=net/2) ||
                (ahead>=6*16 && (samples[0]-sent)*dir>=6*16 &&
                 (samples[1]-sent)*dir>=6*16)))
                glide=dir;
            if(!glide || ahead<4)return sent;
            // Always approach from the moving side. Never advance past the
            // most recent centre, predict a point or replay a missed scan.
            const int limit=4+magnitude(trend)/9;
            return sent+dir*(ahead<limit?ahead:limit);
        }
        void start(unsigned value){
            raw=int(value);speed=run=side=lastStep=0;position=raw*256;
            tracking=false;glide=0;valid=1;samples[0]=raw;
        }
        unsigned sample(unsigned value,unsigned sent,unsigned us,bool otherMoving,bool initial){
            const int v=int(value),step=v-raw,offset=v-int(sent);
            const int before=raw-int(sent),prior=lastStep;
            lastStep=step;
            raw=v;
            remember(v,us);
            // A 40 ms velocity time constant suppresses oscillations. The
            // derivative uses the raw scan, including scans skipped by pacing.
            speed=int((int64_t(speed)*40000+int64_t(step)*1000000)/(40000+us));
            auto streak=[](int old,int delta){
                if(delta>0)return old<=0?1:old<8?old+1:old;
                if(delta<0)return old>=0?-1:old>-8?old-1:old;
                return 0;
            };
            run=streak(run,step); side=streak(side,offset);
            // The centre can rock across the previous point after a drag.
            // Do not let one diagonal excursion release both axes. A moving
            // axis follows its established direction immediately, but loses
            // that privilege on a stop, a sharp slowdown or a reversal.
            const bool forward=(run>0 && offset>0) || (run<0 && offset<0);
            const int travel=magnitude(offset);
            const bool continuing=tracking && forward && magnitude(run)>=2 &&
                magnitude(step)*3>=magnitude(prior);
            const bool turning=!tracking && otherMoving && travel>=8*16 && magnitude(before)<2*16;
            // Confirm the excursion itself, not just its sign. A small
            // same-side wobble followed by one outlier is not a restart.
            const bool leaving=forward && (
                (travel>=6*16 && magnitude(before)>=6*16 &&
                 magnitude(run)>=2 && magnitude(side)>=2) ||
                (travel>=4 && magnitude(run)>=8));
            const bool clean=valid>=5 && magnitude(run)>=4 && prior==step &&
                samples[2]-samples[3]==step && samples[3]-samples[4]==step;
            const bool brisk=continuing && !glide;
            // Release a rapid restart directly. Keep a noisy, slower
            // approach on the filtered path even after crossing the band.
            const bool restart=leaving && !glide &&
                magnitude(step)+magnitude(prior)>=6*16;
            const bool accelerate=glide && continuing && step*glide>=3*16 && prior*glide>=3*16;
            if((initial && travel>=3*16) || travel>=14*16 || brisk || turning || restart ||
               accelerate || (clean && (continuing || leaving || travel>=16))){
                tracking=true;glide=0;
                position=v*256;
                return value;
            }
            const int out=smooth(int(sent),tracking);
            tracking=glide!=0;
            if(tracking){
                position=out*256;
                return unsigned(out);
            }
            // In the hold state, cap the residual velocity response at
            // 5 Hz. Otherwise pre-stop speed lets the next centroid jump
            // through the low pass even though the finger is stationary.
            const unsigned rate=unsigned(magnitude(speed));
            const unsigned cutoff=1200+(rate<3800?rate:3800);
            const unsigned tau=159155000u/cutoff;
            position+=int((int64_t(v*256-position)*us)/(us+tau));
            const int filtered=(position+128)/256;
            // Anchor to the last delivered point, never the last noisy scan.
            // A sustained slow drag leaves the hold band independently of
            // speed. Do not feed old motion back after a direction change.
            if(magnitude(filtered-int(sent))<6*16 || magnitude(side)<5)return sent;
            if((filtered>int(sent))!=(offset>0) || !offset)return sent;
            return magnitude(filtered-int(sent))<magnitude(offset)?unsigned(filtered):value;
        }
    } axisX{},axisY{};
    HesFinger single{};
    uint64_t sampledNs=0;
    bool firstScan=false;
#ifdef HES_TOUCH_DIAG
    uint64_t downNs=0;
    unsigned scans=0,quiet=0,delivered=0,smoothed=0,bursts=0;
#endif
    // After six complete lifts in 500 ms, qualify new presses until the
    // surface has been quiet for a second. Never delay an existing lift.
    uint64_t lifts[6]{},lastRaw=0,startNs=0;
    unsigned cursor=0,seen=0;
    bool guarded=false,pending=false;
    HesFinger anchor{};
    bool confirm(const HesFinger *p,unsigned n,uint64_t now,bool held){
        if(!n){pending=false;return true;}
        if(now<lastRaw || now-lastRaw>=1000000000ull){
            guarded=pending=false;
            seen=cursor=0;
        }
        if(now-lastRaw>40000000ull)pending=false;
        lastRaw=now;
        if(held || !guarded || n>=ICELAND_TNOISE_FLOOD){
            pending=false;
            return true;
        }
        if(pending){
            for(unsigned i=0;i<n;i++){
                if(p[i].id!=anchor.id || distance(p[i].x,anchor.x)>96*16 ||
                   distance(p[i].y,anchor.y)>96*16)continue;
                return now-startNs>=20000000ull;
            }
        }
        anchor=p[0];startNs=now;pending=true;
        return false;
    }
    bool prepare(const HesFinger *&p,unsigned &count,uint64_t now,bool accepted){
        iceland_tnoise_pt samples[10];
        unsigned mask=0;
        bool moved=false;
        for(unsigned i=0;i<count;i++){
            const auto &f=p[i];
            samples[i]={uint8_t(f.id+1),uint16_t(f.x*10/16),uint16_t(f.y*10/16)};
            mask|=1u<<f.id;
            const auto &last=previous[f.id];
            if(distance(f.x,last.x)>3 || distance(f.y,last.y)>3)moved=true;
        }
        auto action=iceland_tnoise_frame(&noise,now/1000000,samples,count);
        if(action!=ICELAND_TNOISE_PASS){
            if(count)countTouch(TouchCount::Noise);
            // Keep the last good position during a jump. For a flood, allow
            // the normal release path to retry a previously detached sink.
            if(noise.had_down)return false;
            count=0;
            return true;
        }
        // Changes to the active ID set and all lifts bypass move pacing.
        if(!count || mask!=ids || now<publishedNs)return true;
        if(count==1 && accepted){
            const auto &last=previous[p->id];
            if(now<sampledNs || now-sampledNs>80000000ull){
                axisX.start(p->x);axisY.start(p->y);
            }else{
                const unsigned elapsed=unsigned((now-sampledNs)/1000);
                const unsigned us=elapsed<500?500:elapsed;
                const bool wasX=axisX.tracking,wasY=axisY.tracking;
                // Preserve the leading edge of a drag at touchdown. Once
                // sampled, a pause on this same tip never re-arms it.
                const auto dx=distance(p->x,last.x),dy=distance(p->y,last.y);
                const bool initial=firstScan && dx*dx+dy*dy>=(6*16)*(6*16);
                single={p->id,axisX.sample(p->x,last.x,us,wasY,initial),
                              axisY.sample(p->y,last.y,us,wasX,initial)};
                p=&single;
                moved=distance(p->x,last.x)>3 || distance(p->y,last.y)>3;
            }
            firstScan=false;sampledNs=now;
#ifdef HES_TOUCH_DIAG
            ++scans;
            if(!moved)++quiet;
#endif
        }
        const uint64_t minimum=(count==1 && accepted && moved)?dragNs:moveNs;
        if(now-publishedNs>=minimum && (moved || !accepted))return true;
        countTouch(TouchCount::Paced);
        return false;
    }
    void commit(const HesFinger *p,unsigned count,uint64_t now){
        pending=false;
        firstScan=count==1 && ids!=(1u<<p->id);
#ifdef HES_TOUCH_DIAG
        if(count!=1 || ids!=(1u<<p->id)){
            downNs=now;scans=quiet=delivered=smoothed=bursts=0;
        }else{
            ++delivered;
            const auto &prior=previous[p->id];
            const auto dx=distance(p->x,prior.x),dy=distance(p->y,prior.y);
            if(p==&single && ((dx && axisX.glide) || (dy && axisY.glide)))++smoothed;
            if(now>=publishedNs && now-publishedNs>=25000000 &&
               (dx>=6*16 || dy>=6*16))++bursts;
        }
#endif
        if(count==1 && p!=&single){
            axisX.start(p->x);axisY.start(p->y);sampledNs=now;
        }else if(count!=1){
            sampledNs=0;axisX={};axisY={};single={};
        }
        if(!count && ids){
            lifts[cursor]=now;
            cursor=(cursor+1)%6;
            if(seen<6)++seen;
            if(seen==6 && now-lifts[cursor]<=500000000ull)guarded=true;
        }
        ids=0;
        for(unsigned i=0;i<count;i++){
            ids|=1u<<p[i].id;
            previous[p[i].id]=p[i];
        }
        publishedNs=now;
    }
};
}
