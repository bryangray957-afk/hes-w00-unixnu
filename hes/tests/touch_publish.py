"""Run HES publication with the pinned Sheng helper and a mock HID sink."""
import os
from pathlib import Path
import subprocess, tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'hes/package/HesInput.cpp').read_text()
publish=source[source.index('extern "C" bool hes_touch_frame('):source.index('extern "C" bool hes_start_input() {')]
test=r"""
#include "HesBoard.h"
#include "TouchLid.h"
#include <cassert>
#include <initializer_list>
#ifdef HES_GOODIX
#include "HesTouchFilter.h"
unsigned hes_touch_path[7];
uint64_t clockNs;
uint64_t mach_absolute_time(){return clockNs;}
void absolutetime_to_nanoseconds(uint64_t t,uint64_t *out){*out=t;}
unsigned acceptedSeq,markers,idleLiftSeq;
void hes_record(const char *s){assert(!strcmp(s,"MARK THP FILTER FLOOD"));++markers;}
#endif
bool input=true;
unsigned native_touch_seq,native_touch_count;
int native_touch_ids[12],native_touch_xs[12],native_touch_ys[12];
struct Sink {
    unsigned calls=0;
    bool online=true;
    bool send(){++calls;return online;}
} touch;
"""+publish+r"""
int main(){
    HesFinger fingers[2]{};
    fingers[0].id=1; fingers[1].id=2;
    for(int i=0;i<120;++i)assert(hes_touch_frame(nullptr,0));
    assert(!touch.calls && !native_touch_seq);
    for(unsigned n=1;n<=2;++n)assert(hes_touch_frame(fingers,n));
    assert(hes_touch_frame(fingers,1));
    assert(touch.calls==3 && native_touch_count==1);
    touch.online=false;
    assert(!hes_touch_frame(nullptr,0));
    touch.online=true;
    assert(hes_touch_frame(nullptr,0));
    for(int i=0;i<120;++i)assert(hes_touch_frame(nullptr,0));
    assert(touch.calls==5 && !native_touch_count && native_touch_seq==10);
    assert(hes_touch_frame(fingers,1) && hes_touch_frame(nullptr,0));
    assert(touch.calls==7);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'test'
    subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17','-fsanitize=address,undefined','-Ihes/package',
                    '-Isheng/package','-x','c++','-','-o',exe],input=test,text=True,cwd=root,check=True)
    subprocess.run([exe],check=True)
print('Sheng/HES HID idle, multi-touch, lift and retry passed')

paced=test.split('int main()')[0]+r"""
int main(){
    HesFinger f[10]{};
    for(unsigned i=0;i<10;++i)f[i]={i,144,1600};
    auto send=[&](unsigned count,unsigned advance=2,bool ack=true){
        clockNs+=uint64_t(advance)*1000000;
        unsigned prior=touch.calls;
        assert(hes_touch_frame(f,count));
        if(ack && touch.calls!=prior)acceptedSeq=native_touch_seq;
        return touch.calls!=prior;
    };
    // A pre-pair notification that never reached handleReport must be
    // retried, even with identical coordinates. An acknowledged hold is quiet.
    assert(send(1,0,false));
    assert(hes_touch_path[5]==1 && hes_touch_path[6]==1);
    assert(!send(1,7) && send(1,1));
    for(unsigned i=0;i<500;i++)assert(!send(1));
    assert(hes_touch_path[4]==501 && hes_touch_path[5]==2);
    // HID units are 1/16 px. Small variations at rest must not look
    // like a stream of swipes. Keep one continuous press for 8 s.
    const auto home=f[0];
    f[0].x+=3;assert(!send(1));
    f[0].x+=1;assert(!send(1));
    uint32_t seed=13;
    auto noise=[&](){seed=seed*1664525u+1013904223u;return int(seed>>16)%49-24;};
    for(unsigned i=0;i<1000;i++){
        f[0].x=int(home.x)+noise();
        f[0].y=int(home.y)+noise();
        assert(!send(1,8));
    }
    assert(native_touch_count==1 && native_touch_xs[0]==int(home.x) &&
           native_touch_ys[0]==int(home.y));
    // A vertical drag is not a reason to release the horizontal hold.
    // A fast start and reversal both pass on the first eligible sample.
    f[0].y=home.y+240;assert(send(1,8));
    assert(native_touch_xs[0]==int(home.x) && native_touch_ys[0]==int(f[0].y));
    f[0].y=home.y;assert(send(1,8) && native_touch_ys[0]==int(home.y));
    unsigned slow=0;
    for(unsigned i=1;i<=80;i++){
        f[0].x=int(home.x)+noise();f[0].y=home.y+20*i;
        if(send(1,8))++slow;
        assert(native_touch_xs[0]==int(home.x));
        if(i>=8)assert(native_touch_ys[0]==int(f[0].y));
    }
    assert(slow>=73);
    // Stop, lift and reuse the ID. No old position may leak to a new tip.
    assert(send(0,0));f[0]=home;assert(send(1,0));
    for(unsigned i=0;i<16;i++){f[0].x+=4;send(1);}
    auto start=touch.calls;
    for(unsigned i=0;i<500;i++){
        f[0].x+=4;
        assert(send(1)==(i%4==3));
    }
    assert(touch.calls-start==125);
    // Typical HES cadence lies just below the legacy 7.5 ms pacer.
    // A real drag must not fall to half the hardware rate.
    for(unsigned i=0;i<120;i++){
        f[0].y+=128;
        clockNs+=250000;
        assert(send(1,7) && native_touch_ys[0]==int(f[0].y));
    }
    // Hold the same tip after a sustained swipe. At 7.25 ms/scan a
    // 4-by-5 px diagonal used to reopen both axes at every reversal.
    const auto stop=f[0];
    auto scan=[&](){clockNs+=250000;return send(1,7);};
    for(unsigned i=0;i<1104;i++){
        f[0].x=int(stop.x)+(i%2?64:-64);
        f[0].y=int(stop.y)+(i%2?80:-80);
        assert(!scan());
    }
    for(unsigned i=0;i<1104;i++){
        f[0].x=int(stop.x)+noise()*3;
        f[0].y=int(stop.y)+(i%29?noise()*3:10*16);
        assert(!scan());
    }
    assert(native_touch_ys[0]==int(stop.y) && native_touch_xs[0]==int(stop.x));
    f[0]=stop;assert(!scan());
    for(unsigned i=1;i<=16;i++){
        f[0].y=stop.y-i*96;
        assert(scan()==(i>=2));
        if(i>=2)assert(native_touch_ys[0]==int(f[0].y));
    }
    f[0].y+=16*16;
    assert(scan() && native_touch_ys[0]==int(f[0].y));
    const auto end=f[0];
    assert(!scan());
    // A slower restart accumulates relative to the published endpoint.
    // Two consecutive samples outside the hold band resume the drag.
    for(unsigned i=1;i<=16;i++){
        f[0].y=end.y+i*64;
        assert(scan()==(i>=3));
        if(i>=3)assert(native_touch_ys[0]==int(f[0].y));
    }
    assert(send(2,0) && send(1,0));
    f[0].id=9;assert(send(1,0) && native_touch_ids[0]==9);
    assert(send(0,0) && !send(0));
    // Slow drags with quantised coordinates: +0.5 px, +1 px, repeat.
    // The old strict run restarted at each zero and typically delivered
    // only 10 out of 160 scans, jumping up to 7.5 px per publication.
    for(int direction:{1,-1}){
        f[0]={0,14000,19000};
        assert(send(1,1100));
        int last=14000;
        unsigned reports=0;
        for(unsigned i=1;i<=160;++i){
            f[0].x=int(f[0].x)+direction*int((i%3)*8);
            f[0].y=19000+(i%2?12:-12);
            if(!scan())continue;
            int current=native_touch_xs[0];
            int delta=direction*(current-last);
            assert(delta>=4 && delta<=24);
            assert(native_touch_ys[0]==19000);
            assert((int(f[0].x)-current)*direction>=0);
            ++reports;last=current;
        }
        assert(reports>=145 && (int(f[0].x)-last)*direction<=16);
        for(int i=0;i<10;++i)scan();
        const int anchored=native_touch_xs[0];
        for(unsigned i=0;i<1104;++i){
            f[0].x=anchored+noise();f[0].y=19000+noise();
            assert(!scan());
        }
        // A rapid diagonal motion and a new tip must not inherit the
        // accumulated direction or lag of the preceding slow movement.
        f[0].x=anchored-direction*256;f[0].y=18500;
        assert(scan() && native_touch_xs[0]==int(f[0].x) && native_touch_ys[0]==18500);
        assert(send(0,0));
    }
    // ID 0 must be included by the 1-based Iceland teleport filter.
    f[0].id=0;f[0].x=0;assert(send(1));
    f[0].x=8800;
    assert(!send(1,8) && !send(1,8) && send(1,8));
    assert(native_touch_xs[0]==8800);
    assert(send(7) && !native_touch_count && markers==1);
    assert(!send(10) && !send(1,119) && send(1,1));
    assert(hes_touch_path[3]==5); // two jumps, two floods and cooldown
    assert(markers==1 && native_touch_count==1);
    touch.online=false;
    assert(!hes_touch_frame(f,7));
    touch.online=true;
    assert(send(7) && !native_touch_count && !send(7));
    assert(!send(0) && send(1,120));
    assert(send(0,0));
    f[0].x=hes::maxX;f[0].y=hes::maxY;
    assert(send(1) && native_touch_xs[0]==int(hes::maxX) && native_touch_ys[0]==int(hes::maxY));
    assert(!hes_touch_frame(f,11));
    assert(send(0));
    for(int i=0;i<6;i++)assert(send(1,i?40:1100) && send(0,10));
    for(int i=0;i<1000;i++)assert(!send(1,40) && !send(0,10));
    assert(hes_touch_path[2]==1000);
    assert(!send(1,10) && !send(1,10));
    f[0].x-=200*16;
    assert(!send(1,10) && !send(1,10) && send(1,10));
    assert(send(0,1));
    assert(send(1,1000) && send(0,1));
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'paced'
    subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17','-fsanitize=address,undefined','-Ihes/package',
                    '-Isheng/package','-Iiceland/package/touch','-DHES_GOODIX=1',
                    '-x','c++','-','-o',exe],input=paced,text=True,cwd=root,check=True)
    subprocess.run([exe],check=True)
print('HES/Iceland HID 8 s noisy hold, drag-stop jitter, restart, fast reversal, 500 Hz moves, ACK retry, flood and lift OK')

burst=paced.split('    // A pre-pair')[0]+r"""
    assert(!send(7,1000));
    assert(!send(8,20));
    // Residual contacts must not keep renewing the original 120 ms cooldown.
    for(unsigned i=0;i<11;i++)assert(!send(3+i%4,10));
    assert(send(1,10) && native_touch_count==1);
    assert(send(0,2) && native_touch_count==0);
    assert(send(3,10) && native_touch_count==3);
    assert(send(0));
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'paced'
    subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17','-fsanitize=address,undefined','-Ihes/package',
                    '-Isheng/package','-Iiceland/package/touch','-DHES_GOODIX=1',
                    '-x','c++','-','-o',exe],input=burst,text=True,cwd=root,check=True)
    subprocess.run([exe],check=True)
print('Single-finger recovery after repeated flood and residual contacts OK')
