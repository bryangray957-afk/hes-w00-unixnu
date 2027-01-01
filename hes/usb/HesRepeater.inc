// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "HesRepeater.h"
extern "C" const uint8_t hes_usb_repeater_host[10];
namespace {
hesusb::Repeater hesEusb;
struct HesSpmiRepeater {
    Win core,ids,owners,observer,writeChannel;
    unsigned count=0,apid=~0u;
    ~HesSpmiRepeater(){
        unmapWin(writeChannel);unmapWin(observer);
        unmapWin(owners);unmapWin(ids);unmapWin(core);
    }
    bool owned() const {
        __asm__ volatile("dsb sy" ::: "memory");
        return apid>=2048 && apid<2048+count && core.va[0]==0x80000001 &&
            (core.va[1]&8191)==2048 && (core.va[2]&8191)==count &&
            (ids.va[apid]&8191)==0x7fd && !(owners.va[apid-2048]&7);
    }
    static bool window(Win &w,uint64_t first,uint64_t size){
        const uint64_t base=first&~0x3fffULL;
        if(!mapWin(w,base,(first-base+size+0x3fff)&~0x3fffULL))return false;
        w.va+=(first-base)/4;
        return true;
    }
    bool open(){
        if(!window(core,kSpmiCore,0x1000) || core.va[0]!=0x80000001 ||
           (core.va[1]&8191)!=2048)return false;
        count=core.va[2]&8191;
        if(!count || count>8192-2048 || !window(ids,kSpmiChnlMap,0x8000) ||
           !window(owners,kSpmiChnlOwner1,0x8000))return false;
        for(unsigned i=2048;i<2048+count;i++){
            if((ids.va[i]&8191)!=0x7fd || (owners.va[i-2048]&7))continue;
            if(apid!=~0u)return false;
            apid=i;
        }
        return owned() && window(observer,0xc4c0000ULL+apid*32u,32) &&
               window(writeChannel,kSpmiChnls+apid*512u,512) && owned();
    }
    bool read(uint8_t reg,uint8_t &v){
        return owned() && !spmiRead8(observer.va,32,0,reg,&v);
    }
    bool write(uint8_t reg,uint8_t v){
        if(!((reg>=0x50 && reg<0x5a) || reg==0xe8 || reg==0xed))return false;
        return owned() && !spmiWrite8(writeChannel.va,512,0,reg,v);
    }
};
}
extern "C" int hes_usb_repeater(bool host){
    auto *lock=getLock();
    if(!lock)return -1;
    IOLockLock(lock);
    int rc=0;
    if(host || hesEusb.dirty){
        HesSpmiRepeater path;
        if(!path.open() || !(host?hesEusb.enter(path,hes_usb_repeater_host):hesEusb.restore(path)))
            rc=hesEusb.dirty?-2:-1;
    }
    IOLockUnlock(lock);
    return rc;
}
