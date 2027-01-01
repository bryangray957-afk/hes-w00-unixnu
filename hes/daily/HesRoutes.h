#pragma once
#include "../ufs/routes.h"

namespace hes {
// Late routes for the existing HES WLAN, audio and sensor drivers. All
// operations are serialized with the root reader and USB/Goodix transitions.
struct ServiceRoutes {
    static constexpr unsigned wlanMatch=0x80011400,bank=80;
    static constexpr unsigned ids[]={wlanMatch,0x80001001,0x80001081,0x80001041,
        0x80001061,0x80001003,0x80001083,0x80001043,0x80001063};
    static constexpr unsigned count=sizeof(ids)/sizeof(*ids);
    struct Claim {unsigned slot,prior;};
    Claim owned[count]{};
    unsigned version=0;
    static unsigned index(unsigned match){
        for(unsigned i=0;i<count;i++)if(ids[i]==match)return i;
        return count;
    }
    static bool freeSlot(unsigned i,unsigned smr,unsigned target){
        // Do not recycle a disabled firmware SID, or any boot or USB slot.
        return i>=6 && i<116 && !smr && hesufs::TouchRoutes::idle(target);
    }
    unsigned revision() const {return __atomic_load_n(&version,__ATOMIC_ACQUIRE);}
    // The four non-secure video streams share a translating bank, never
    // CB80 (peripheral bypass). Reserve them together under diskLock.
    static constexpr unsigned videoIds[]={0x80001940,0x80001943,0x80001944,0x80001a20};
    static constexpr unsigned videoBank=79, streams=sizeof(videoIds)/sizeof(*videoIds);
    template<class Read,class Write,class Program>
    bool attachVideo(hesufs::Inventory &base,hesufs::Inventory *usb,unsigned *slots,
                     Read read,Write write,Program program){
        const unsigned start=revision();
        if((start&1) || !slots || base.video || base.serviceVersion!=start ||
           (usb && (usb->video || usb->serviceVersion!=start || usb->services!=base.services)))
            return false;
        auto &inv=usb?*usb:base;
        unsigned prior[streams]{},n=0;
        for(unsigned i=116;i-- > 0;){
            unsigned m=inv.match[i];
            if(i!=3 && (base.match[i]!=m || inv.route[i]!=base.route[i]))return false;
            if(m>>31){
                if((inv.route[i]&0x300ff)==videoBank)return false;
                for(unsigned sid:videoIds)if(!((sid^m)&~(m>>16)&0x7fff))return false;
            }else if(n<streams && i>=6 && !m && !inv.route[i]){
                unsigned before=read(0xc00+4*i);
                if(!freeSlot(i,m,before) || read(0x800+4*i) || read(0xc00+4*i)!=before)continue;
                slots[n]=i;prior[n++]=before;
            }
        }
        if(n!=streams)return false;
        __atomic_store_n(&version,start+1,__ATOMIC_SEQ_CST);
        bool ok=program(videoBank,true);
        unsigned touched=0;
        for(unsigned k=0;ok && k<streams;k++){
            unsigned m=0x800+slots[k]*4,r=m+0x400;
            if(read(m) || read(r)!=prior[k]){ok=false;break;}
            touched++;
            write(r,videoBank);
            if(read(m) || read(r)!=videoBank){ok=false;break;}
            write(m,videoIds[k]);
            ok=read(m)==videoIds[k] && read(r)==videoBank;
        }
        for(unsigned k=0;ok && k<streams;k++)
            ok=read(0x800+slots[k]*4)==videoIds[k] && read(0xc00+slots[k]*4)==videoBank;
        if(!ok){
            bool detached=true;
            while(touched){
                unsigned k=--touched,m=0x800+slots[k]*4,r=m+0x400;
                if(read(m)==videoIds[k] && read(r)==videoBank)write(m,0);
                if(!read(m) && read(r)==videoBank)write(r,prior[k]);
                if(read(m) || read(r)!=prior[k])detached=false;
            }
            if(detached)program(videoBank,false);
        }
        auto publish=[&](hesufs::Inventory &dst){
            if(ok){
                for(unsigned k=0;k<streams;k++){
                    dst.match[slots[k]]=videoIds[k];dst.route[slots[k]]=videoBank;
                }
                dst.video=streams;
            }
            dst.serviceVersion=start+2;
        };
        publish(base);
        if(usb)publish(*usb);
        __atomic_store_n(&version,start+2,__ATOMIC_RELEASE);
        return ok;
    }
    template<class Read,class Write>
    bool change(hesufs::Inventory &base,hesufs::Inventory *usb,unsigned slot,unsigned match,
                unsigned cb,bool reuse,bool remove,Read read,Write write){
        const unsigned id=index(match),start=revision();
        if(id==count || cb!=bank || slot<6 || slot>=116 || (start&1) ||
           (remove && (reuse || match!=wlanMatch)) || base.serviceVersion!=start)return false;
        if(usb && (usb->serviceVersion!=start || usb->services!=base.services || usb->video!=base.video ||
                   usb->match[slot]!=base.match[slot] || usb->route[slot]!=base.route[slot]))return false;
        const unsigned m=0x800+slot*4,r=0xc00+slot*4;
        unsigned before=read(r);
        auto exact=[&](unsigned s,unsigned t){
            return read(m)==s && read(r)==t && read(m)==s && read(r)==t;
        };
        auto &claim=owned[id];
        if(reuse || remove){
            if(claim.slot!=slot || !base.services || base.match[slot]!=match ||
               base.route[slot]!=bank || !exact(match,bank))return false;
            if(reuse)return true;
        }else{
            if(claim.slot || base.services>=count || base.route[slot] ||
               !freeSlot(slot,base.match[slot],before) || !exact(0,before))return false;
            for(unsigned i=0;i<116;i++){
                unsigned other=base.match[i];
                if(!(other>>31))continue;
                if(!((other^match)&~((other|match)>>16)&0x7fff))return false;
                if((base.route[i]&0x300ff)==bank){
                    unsigned j=index(other);
                    if(j==count || owned[j].slot!=i || base.route[i]!=bank)return false;
                }
            }
        }
        // Odd revisions are never used by EP0. Publish the new expected
        // values only after both registers have passed live readback.
        __atomic_store_n(&version,start+1,__ATOMIC_SEQ_CST);
        bool ok=false;
        if(remove){
            write(m,0);
            if(exact(0,bank)){
                write(r,claim.prior);
                ok=exact(0,claim.prior);
            }
        }else{
            write(r,bank);
            if(exact(0,bank)){
                write(m,match);
                ok=exact(match,bank);
            }
            // A failed install may have changed only the disabled target.
            if(!ok && exact(0,bank))write(r,before);
        }
        if(ok)claim=remove?Claim{}:Claim{slot,before};
        auto publish=[&](hesufs::Inventory &inv){
            if(ok){
                inv.match[slot]=remove?0:match;
                inv.route[slot]=remove?0:bank;
                inv.services=remove?inv.services-1:inv.services+1;
            }
            inv.serviceVersion=start+2;
        };
        publish(base);
        if(usb)publish(*usb);
        __atomic_store_n(&version,start+2,__ATOMIC_RELEASE);
        return ok;
    }
};
}
