// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include "QcomRpmh.h"

// DRV2. Only the pre-publication storage bootstrap can precede these
// owners. The IRQ handler never acquires the transaction mutex.
extern "C" bool hes_rsc_vote(volatile uint32_t *,const uint32_t *,const uint32_t *,unsigned);
extern "C" bool hes_rsc_enable_dsp(volatile void *);
extern "C" void hes_rsc_irq(volatile void *);

// These shared APPS votes are only raised. A zero/unreadable baseline is
// not permission to replace an inherited firmware/display/storage vote.
enum class HesRscKind : unsigned { Level, Bandwidth, EnableMask };
enum class HesRscResult : unsigned { Error, Inherited, Satisfied };
extern "C" HesRscResult hes_rsc_raise(volatile uint32_t *,unsigned,unsigned,HesRscKind);
namespace hes::rsc {
constexpr unsigned base=0xd00;
struct Active {
    unsigned busy=0,ack=0;
    unsigned count=0,addr[2]{},value[2]{},msg[2]{};
    struct Floor {unsigned address=0,value=0; HesRscKind kind=HesRscKind::Level;};
    Floor known[8]{};
    // Called with the short IRQ lock, both from SPI 5 and polling.
    // Never consume the DSP's bit, or an unowned firmware completion.
    template<class IO> void service(IO &io){
        if(!busy || ack)return;
        const unsigned status=io.read(base+4);
        if(status==~0u || !(status&1))return;
        io.write(base+8,1);
        ack=1;
    }
    template<class IO> static bool enable(IO &io,unsigned bit){
        const unsigned v=io.read(base);
        if(v==~0u)return false;
        if(!(v&bit))io.write(base,v|bit);
        return io.read(base)==(v|bit);
    }
    struct Reply {unsigned data=0;bool valid=false;};
    template<class IO> bool finish(IO &io,const QcomRscLayout &l,bool late=false,Reply *reply=nullptr){
        // An unrelated owner or a reset may have taken the set after a
        // timeout. Acknowledge only our exact set before reusing it.
        if(late)for(unsigned i=0;i<count;i++){
            if(io.read(base+l.cmd_msgid+i*l.cmd_stride)!=msg[i] ||
               io.read(base+l.cmd_addr+i*l.cmd_stride)!=addr[i] ||
               io.read(base+l.cmd_data+i*l.cmd_stride)!=value[i] ||
               io.read(base+l.cmd_enable)!=((1u<<count)-1))return false;
        }
        if(!io.completed(*this))return false;
        const unsigned status=io.read(base+l.status);
        if(status==~0u || !(status&1))return false;
        // Clearing CTRL or CMD_ENABLE can invalidate the response registers.
        // A malformed completed read must still retire, without publishing data.
        if(reply){
            const unsigned result=io.read(base+l.cmd_data+4);
            reply->valid=result!=~0u && (result&(1u<<16));
            if(reply->valid)reply->data=io.read(base+l.cmd_data+8);
        }
        io.arm(*this,false);
        io.write(base+l.control,0);
        io.write(base+l.cmd_enable,0);
        io.write(base+l.wait_for_cmpl,0);
        count=0;
        return true;
    }
    template<class IO> bool vote(IO &io,const unsigned *a,const unsigned *v,unsigned n,unsigned *reply=nullptr){
        if(reply && (n!=1 || !v || *v))return false;
        if(!a || !v || !n || n>2)return false;
        for(unsigned i=0;i<n;i++)if(!a[i] || (a[i]&3))return false;
        const unsigned id=io.read(0);
        const unsigned major=(id>>16)&255;
        if(major!=3 && major!=4)return false;
        const auto l=qcom_rsc_layout(id);
        // A late response after timeout can retire the old command, but
        // can never count as completion of the new one.
        bool idle=false;
        for(unsigned i=0;i<100;i++){
            const unsigned s=io.read(base+l.status);
            if(s!=~0u && (s&1) && (!count || finish(io,l,true)) &&
               !io.read(base+l.cmd_enable) && !(io.read(base+l.irq_status)&1) &&
               !(io.read(base+l.control)&(1u<<24))){idle=true;break;}
            io.delay();
        }
        if(!idle)return false;
        QcomRpmhWrite writes[16];
        const unsigned total=qcom_rpmh_active_request(&l,0,a,v,n,writes,16);
        const unsigned saved=io.read(base);
        if(!total || saved==~0u || !enable(io,1))return false;
        count=n;
        for(unsigned i=0;i<n;i++){addr[i]=a[i];value[i]=v[i];}
        // Same active-only TCS layout as CanoeRsc. A read must not retain
        // any command's old data. Only one response register is consumed.
        for(unsigned i=0;i<total;i++)for(unsigned j=0;j<n;j++){
            if(writes[i].offset!=l.cmd_msgid+j*l.cmd_stride)continue;
            if(reply)writes[i].value=((id>>8)&65535)>=0x405?0x104u:0x108u;
            msg[j]=writes[i].value;
        }
        for(unsigned i=0;i<total-1;i++)io.write(base+writes[i].offset,writes[i].value);
        io.arm(*this,true);
        io.write(base+writes[total-1].offset,writes[total-1].value);
        Reply snapshot;
        bool done=false;
        for(unsigned i=0;i<1000;i++){
            if(finish(io,l,false,reply?&snapshot:nullptr)){done=true;break;}
            io.delay();
        }
        // On timeout retain command ownership. Never tear down a running
        // set or overwrite IRQ_ENABLE for another client.
        if(!(saved&1)){
            const unsigned current=io.read(base);
            if(current!=~0u && (current&1))io.write(base,current&~1u);
        }
        if(done && reply){
            if(!snapshot.valid)return false;
            *reply=snapshot.data;
        }
        return done;
    }
    static unsigned merge(unsigned a,unsigned b,HesRscKind kind){
        if(kind==HesRscKind::Level)return a>b?a:b;
        // x and y are separate 14-bit quantities. Enable resources use
        // OR, not max, so storage and display can own different bits.
        const unsigned ax=a&0xfffc000u,bx=b&0xfffc000u;
        const unsigned ay=a&0x3fffu,by=b&0x3fffu;
        return (ax>bx?ax:bx)|(kind==HesRscKind::EnableMask?(ay|by):(ay>by?ay:by));
    }
    template<class IO> HesRscResult raise(IO &io,unsigned address,unsigned request,HesRscKind kind){
        using Result=HesRscResult;
        const bool arc=kind==HesRscKind::Level;
        if(!address || !request || (address&3) || (arc?request>=16:request>>28))return Result::Error;
        Floor *slot=nullptr;
        for(auto &f:known){
            if(f.address==address){if(f.kind!=kind)return Result::Error;slot=&f;break;}
            if(!slot && !f.address)slot=&f;
        }
        if(!slot)return Result::Error;
        unsigned zero=0,prior=0,check=0;
        if(!vote(io,&address,&zero,1,&prior))return Result::Error;
        // Some v4.03 DRVs answer every read with zero, including resources
        // known to be live. Never infer that the current request is zero.
        if(!prior || (arc?prior>=16:(prior&0x90000000u)))return Result::Inherited;
        const unsigned existing=arc?prior:prior&0xfffffffu;
        if(!existing)return Result::Inherited;
        const unsigned floor=merge(existing,slot->value,kind);
        *slot={address,floor,kind};
        const unsigned combined=merge(floor,request,kind);
        if(combined==existing)return Result::Satisfied;
        // No other HES writer can intervene, but firmware may still change
        // the vote. A raced sample never authorizes a lower write.
        if(!vote(io,&address,&zero,1,&check))return Result::Error;
        if(check!=prior)return Result::Inherited;
        const unsigned value=arc?combined:combined|0x60000000u;
        if(!vote(io,&address,&value,1))return Result::Error;
        slot->value=combined;
        if(!vote(io,&address,&zero,1,&check))return Result::Error;
        if(arc?check!=combined:((check&0x9fffffffu)!=combined))return Result::Error;
        return Result::Satisfied;
    }
};
}
