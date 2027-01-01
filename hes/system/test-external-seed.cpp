#define HES_EXTERNAL_SEED 1
#include "../ufs/store_slot.h"
#include "../../upstream/drivers/RamBlock/SparseDisk.h"
#include <CommonCrypto/CommonDigest.h>
#include <cassert>
#include <fstream>
#include <vector>
using namespace hesext;
struct SeedSlot {
    alignas(4096) uint32_t w[16384]{};
    uint32_t syncBytes=0,full=0,live=0,syncs=0,commands=0;
    uint32_t door=0,note=0,status=0x400;
    unsigned fault;
    static constexpr uint32_t base=0xbd220000,task=0xc0001000;
    explicit SeedSlot(unsigned f):fault(f){w[15360]=0x5a17;}
    bool heldCurrent(){return ++live!=fault;}
    bool held(){return ++full+10!=fault;}
    void sync(){
        if(++syncs==1 && fault==13)w[1]=1;
        if(syncs==1 && fault==14)w[256]^=1;
    }
    void shortWait(){
        if(fault!=15){door=0;note=1;status=0x401;}
    }
    void wait(){assert(fault==15);}
    unsigned read(unsigned reg){
        switch(reg){
            case 0x50:return base;
            case 0x70:return task;
            case 0x60:case 0x34:return 1;
            case 0x30:return 0x10f;
            case 0x58:return door;
            case 0x64:return note;
            case 0x20:return status;
            default:return 0;
        }
    }
    void write(unsigned reg,unsigned v){
        assert(v==1);
        if(reg==0x64){note=0;return;}
        if(reg==0x20){status=0x400;return;}
        assert(reg==0x58 && !commands && full==1 && syncs==1);
        ++commands;door=1;
        auto q=reinterpret_cast<uint8_t *>(w+256);
        assert(q[16]==0x28 && q[24]==14 && q[14]==224 && !q[15]);
        assert(w[0]==0x05000000 && w[280]==base+4096 && w[283]==57343 && syncBytes==61440);
        w[2]=0;q[32]=0x21;
        if(fault==16)q[44]=1;
        w[1024]=9;w[15359]=21;
    }
};
static void slots(){
    using namespace hesstore;
    Command cmd{};
    Completion reply{};
    uint8_t buf[57344]={};
    for(unsigned f:{0u,1u,2u,3u,4u,11u,12u,13u,14u,15u,16u}){
        SeedSlot slot(f);
        buf[0]=0;
        assert(cmd.build(hesext::stop-14,14,false));
        assert(executeSlot<true>(slot,slot.w,slot.base,slot.task,cmd,sizeof buf,buf,nullptr,reply)==!f);
        assert(slot.w[15360]==0x5a17);
        if(!f)assert(slot.full==2 && slot.live==4 && slot.syncs==2 && buf[0]==9 && buf[sizeof buf-4]==21);
        else assert(!buf[0]);
        if(f==1 || f==11 || f==13 || f==14)assert(!slot.commands);
    }
    SeedSlot slot(0);
    assert(!executeSlot(slot,slot.w,slot.base,slot.task,cmd,sizeof buf,buf,nullptr,reply));
    assert(cmd.build(first,8,false));
    assert(!executeSlot<true>(slot,slot.w,slot.base,slot.task,cmd,32768,buf,nullptr,reply));
    assert(cmd.build(first,8,true));
    assert(!executeSlot<true>(slot,slot.w,slot.base,slot.task,cmd,32768,nullptr,buf,reply));
    cmd={};cmd.bytes[0]=1;cmd.bytes[16]=0x35;
    assert(!executeSlot<true>(slot,slot.w,slot.base,slot.task,cmd,0,nullptr,nullptr,reply));
    assert(!slot.commands && !slot.full && !slot.live);
}
static std::vector<uint8_t> file(const char *p){
    std::ifstream f(p,std::ios::binary|std::ios::ate);
    assert(f && f.tellg()>0 && uint64_t(f.tellg())<=limit);
    std::vector<uint8_t> v(f.tellg());
    f.seekg(0);assert(f.read((char*)v.data(),v.size()));return v;
}
int main(int argc,char **argv){
    assert(argc==3);
    slots();
    auto stub=file(argv[1]),data=file(argv[2]);
    std::vector<uint8_t> out(data.size());
    auto hash=[](const uint8_t *p,uint64_t n,uint8_t *d){CC_SHA256(p,CC_LONG(n),d);};
    hesstore::Command cmd;
    assert(!cmd.build(start-1,1,false) && !cmd.build(stop,1,false));
    assert(!cmd.build(stop-1,2,false) && !cmd.build(start,15,false));
    assert(!cmd.build(start,14,true) && !cmd.build(hesstore::first,9,false));
    assert(!cmd.build(start,1,true) && !cmd.build(stop-1,1,true));
    unsigned calls=0;
    auto test=[&](unsigned fail=0,unsigned pages=8){
        calls=0;
        auto read=[&](uint64_t b,unsigned n,uint8_t *p){
            assert(cmd.build(b,n,false) && cmd.bytes[16]==0x28);
            assert(n<=pages);
            assert(b>=start && (b-start+n)*4096<=data.size());
            if(++calls==fail)return false;
            memcpy(p,data.data()+(b-start)*4096,n*4096);return true;
        };
        return load(stub.data(),stub.size(),out.data(),out.size(),read,hash,pages);
    };
    assert(!test(0,0) && !calls && !test(0,15) && !calls);
    for(unsigned pages:{8u,12u,14u}){
        assert(test(0,pages) && out==data);
        assert(calls==(data.size()/4096+pages-1)/pages);
        printf("HES external %u pages, %u requests, two inventory scans per request OK\n",pages,calls);
    }
    uint64_t logical=0;
    assert(ramPackedLayout(out.data(),length(stub.data(),stub.size()),&logical) && logical==1ULL<<34);
    assert(!test(1) && !test(2));
    for(unsigned b:{0,48,56,64,72}){stub[b]^=1;assert(!test());stub[b]^=1;}
    data[4096]^=1;assert(!test());data[4096]^=1;
    data.back()^=1;assert(!test());
    puts("HES external DBR import, read boundaries, write refusal, errors, digest and padding OK");
}
