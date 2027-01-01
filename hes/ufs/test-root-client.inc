// Real client pin, S1 walk and unmap with a software MCQ completion.
struct TestDomain:Board {
    bool attached(){return d.phase()==d.Live;}
    void charge(unsigned, uint64_t,uint64_t){}
    auto mapRoot(const uint64_t *pa,unsigned n,uint16_t *index,CanoeS1::Mapping &m){
        return d.mapRoot(*this,pa,n,index,m);
    }
    bool release(const CanoeS1::Mapping &m,bool ok,const CanoeS1::Mapping *second,bool queued){
        assert(!second && d.used && held && (queued || !submitted));
        return d.release(*this,m,ok);
    }
} hesUfsDomain;
using R=RootRead;
static uint64_t clockTicks=0;
uint64_t hesDeviceClock(){return ++clockTicks;}
void hes_record(const char *str){assert(!strncmp(str,"MARK ROOT DMA ",14) && strlen(str)<96);}
unsigned hesWideLimit(){return 28;}
#include "canoe_snoop.h"
hesufs::RootSnoop hesRootSnoop{};
unsigned failure=0,fences=0;
void hesRootFence(){assert(held);++fences;}
void hesRootReadback(unsigned char *const *va,unsigned n){
    assert(submitted && held && flushes==1 && !fences && fault>=12 && fault<18);
    hesClientSync(va,n,true);
}
unsigned hesEnqueueRoot(unsigned lba,unsigned n,uint64_t addr,bool &failed){
    auto &board=hesUfsDomain;
    assert(held && flushes+fences==1 && R::allowed(lba,n) && R::inClient(addr,n));
    for(unsigned i=0;i<n;i++)assert(board.walk(addr+4096*i)==clientPage(i*4096));
    assert(!board.walk(addr+n*4096));
    if(failure==1 || failure==2){failed=failure==2;return CanoePool::slots;}
    ++submitted;
    return 6;
}
bool hesWaitSlot(unsigned tag,bool direct){assert(tag==6 && direct && submitted==1);return failure!=3;}
void hesWideRelease(unsigned tag){assert(tag==6 && !hesUfsDomain.d.used && flushes+fences==2);++released;}
#include "extracted-client.h"
int main(){
    auto &board=hesUfsDomain;
    auto &s=board.d;
    assert(board.prepare() && s.activate(board));
    R::Scratch scratch{};
    CanoeS1::Mapping maps[8]{};
    auto fill=[&](unsigned j){
        for(unsigned k=0;k<256;k++)scratch.pa[k]=0x180000000ull+(j*512+k*2)*4096;
    };
    auto map=[&](unsigned i,unsigned n){
        return s.mapRoot(board,scratch.pa,n,scratch.index,maps[i]);
    };
    for(unsigned j=0;j<6;j++){
        fill(j);
        assert(map(j,256)==CanoeIova::Mapped);
        assert(maps[j].lease.bus==R::clientBase+j*10*28*4096ull);
        assert(board.walk(maps[j].lease.bus+255*4096)==scratch.pa[255]);
    }
    fill(6);
    assert(map(6,113)==CanoeIova::Unavailable && map(6,112)==CanoeIova::Mapped && s.used==~0ull);
    assert(s.release(board,maps[3],true) && s.release(board,maps[4],true));
    fill(3);
    scratch.pa[255]=scratch.pa[1];
    assert(map(3,256)==CanoeIova::Unavailable);
    fill(3);
    scratch.pa[255]=board.walk(maps[1].lease.bus+4096*251);
    assert(map(3,256)==CanoeIova::Unavailable);
    for(auto pa:{uint64_t(board.base),board.root,board.extension,board.root+10*4096}){
        scratch.pa[255]=pa;
        assert(map(3,256)==CanoeIova::Unavailable);
    }
    fill(3);
    assert(map(3,256)==CanoeIova::Mapped);
    const CanoeS1::Mapping *peers[]={&maps[1],&maps[2],&maps[3]};
    auto before=board.drains;
    assert(s.releaseMany(board,maps[0],true,peers,3) && board.drains==before+1);
    assert(s.release(board,maps[5],true) && s.release(board,maps[6],true) && !s.used);
    IOMemoryDescriptor b;
    auto run=[&](unsigned mode,unsigned n,int expected){
        fault=mode;testRange=n;fences=flushes=submitted=released=queries=0;
        IOMemoryMap *view=nullptr;
        unsigned start=board.drains;
        int result=hesRootClient(&b,0,57510656,n,&scratch,&view);
        assert(result==expected);
        if(result==1){
            assert(held==1 && released==1 && submitted==1 && flushes+fences==2 && board.drains==start+1);
            const bool fast=hesRootSnoop.mode()==hesufs::RootSnoop::Coherent && mode>=12 && mode<18;
            assert(fences==(fast?2u:0u) && (scratch.policy==R::Scratch::Fast)==fast);
            if(mode==12)assert(queries==1);
            if(mode==13)assert(queries==n);
            if(view)view->release();
            b.complete(kIODirectionIn);
        }else if(result==-1){
            assert(held==2 && submitted==1 && !released && s.used && s.phase()==s.Isolated);
            return;
        }else assert(!submitted && !released);
        assert(!held && !views && !s.used && !board.walk(R::clientBase));
    };
    for(unsigned n=5;n<=256;n++){
        run(12,n,1);
        run(13,n,1);
    }
    run(14,255,1);run(15,256,0);
    run(18,129,1);run(19,65,1);run(20,57,1);
    // One XNU cache/managed lookup per logical page, one writable
    // translation per subpage. Keep the UFS/SMMU addresses at 4 KiB.
    hesClientVMShift=14;
    for(unsigned n=5;n<=256;n++){
        cacheCalls=aliasCalls=0; run(12,n,1);
        assert(cacheCalls==(n+3)/4 && aliasCalls==n);
        cacheCalls=aliasCalls=0; run(13,n,1);
        assert(cacheCalls==(n+1)/2 && aliasCalls==n);
    }
    run(19,64,0);run(19,65,0);run(20,57,0);
    // Include the candidate 0xf000 offset from the VM16K panic registers.
    // It would split an XNU page. No command may escape.
    for(unsigned off=0;off<16;++off){
        fault=19;testRange=off+9;submitted=released=queries=0;
        IOMemoryMap *view=nullptr;
        assert(!hesRootClient(&b,off*4096,57510656,9,&scratch,&view));
        assert(queries && !submitted && !released && !held && !view && !views && !s.used);
    }
    hesClientVMShift=13;run(12,64,0);
    hesClientVMShift=12;
    assert(hesRootSnoop.prove([](auto){return 0u;})==1);
    run(13,256,1);run(12,5,1);run(18,129,1);run(19,65,1);run(20,57,1);
    assert(hesRootSnoop.disable());
    run(13,256,1);
    failure=1;run(13,256,0);
    failure=2;run(13,256,-2);
    failure=3;run(13,256,-1);
    puts("Direct UFS: 5..256 pages, all 64 slots, pinned aliases, grouped drain, saturation, poison OK");
}
