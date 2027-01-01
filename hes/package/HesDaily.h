#pragma once
#include "HesBoard.h"
#include "HesBrightness.h"

// Input masks match the Consumer Control collection in NativeHidInput.
// A gesture has exactly one effect. Boot-held keys, long power and system
// key chords never generate an accidental tap or a brightness change.
namespace hes {
enum Action : unsigned { None, Wake, Blank, Louder, Quieter, Brighter, Dimmer, Auto };
struct DailyKeys {
    Debounce debounce{};
    uint64_t since=0,next=0;
    unsigned mask=0;
    bool armed=false,handled=false,repeat=false;
    Action sample(unsigned raw,uint64_t now,bool dark) {
        bool change=debounce.update(raw,now);
        if(!armed){
            if(!raw && !debounce.stable && now-debounce.since>=150)armed=true;
            return None;
        }
        if(change){
            repeat=false;
            const unsigned old=mask;
            mask=debounce.stable;
            if(!mask){
                if(!old || handled || now<since)return None;
                handled=true;
                if(old==2 && now-since<1000)return dark?Wake:Blank;
                if(old==4 || old==8)return dark?Wake:(old==4?Louder:Quieter);
                return None;
            }
            if(old || (mask!=2 && mask!=4 && mask!=8)){
                handled=true;
                repeat=false;
                return None;
            }
            since=now;
            next=now+460;
            handled=dark;
            if(dark)return Wake;
            return None;
        }
        if(!mask || raw!=mask || dark || now<next || now<since)return None;
        if((mask==4 || mask==8) && (!handled || repeat)){
            handled=repeat=true; next=now+140;
            return mask==4?Louder:Quieter;
        }
        return None;
    }
};
struct Light {
    unsigned level=10,applied=~0u,position=10*256;
    bool dark=false,automatic=false,dirty=false;
    void select(unsigned x){
        position=x>maxLight?maxLight:x;
        level=(position+128)>>8;
        dirty=applied!=target();
    }
    void manual(unsigned x){
        automatic=false;
        select(x);
    }
    bool ambientFixed(unsigned fixed){
        if(!automatic || dark || !fixed || fixed>(500u<<16))return false;
        unsigned next=fromNits(fixed);
        if(next<2*256)next=2*256;
        if(next>14*256)next=14*256;
        if(next==position && applied!=~0u)return false;
        select(next);
        return dirty;
    }
    bool ambient(unsigned nits){return nits<=500 && ambientFixed(nits<<16);}
    unsigned lit() const {return interpolate(position,dbvSteps);}
    unsigned target() const {return dark?0:lit();}
    void act(Action key){
        if(key==Blank)dark=true;
        else if(key==Wake)dark=false;
        else if(key==Auto){automatic=!automatic;return;}
        else if(key==Brighter || key==Dimmer){
            if(key==Brighter && level<lastStep)++level;
            if(key==Dimmer && level)--level;
            manual(level*256);
        }else return;
        dirty=applied!=target();
    }
    void confirmed(){applied=target(); dirty=false;}
};
struct DarkTouch {
    bool consumed=false;
    bool suppress(bool touching,bool dark){
        if(!touching){consumed=false;return false;}
        if(dark)consumed=true;
        return consumed;
    }
};
}
