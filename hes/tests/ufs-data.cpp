// Memory-only HES Data admission, failure and power-loss fixtures.
#include "../system/data_service.h"
#include "../ufs/canoe_data_map.h"
#include "../../upstream/drivers/RamBlock/DirectDisk.h"
#include <cstdio>
#include <cassert>
#include <array>
#include <map>
#include <vector>
using namespace hesstore;
using A=DataAdmission;
using C=DataCommand;
using Page=std::array<uint8_t,4096>;
constexpr unsigned meta=unsigned(blocks-pages);
static_assert(sizeof(C)==48 && C::maxPages==256 && meta==129);
static uint8_t seed[32]={4,7,9};
static uint8_t scratch[C::count][C::stride];
static Page zero{};
struct Medium {
    std::map<unsigned,Page> disk,pending;
    unsigned seals=0,syncs=0,writes=0,gpts=0,commands=0,peak=0;
    uint64_t checked=0;
    unsigned failAt=0,stale=0,wrong=0;
    bool failed=false,badGpt=false,changed=false,owned=true;
    uint8_t heads[2][4096]{},entries[16384]{};
    Medium(){
        auto part=[&](unsigned i,const char *s,uint64_t lo,uint64_t hi){
            auto p=entries+(i-1)*128;
            p[0]=1;p[16]=i;
            if(i==65)memcpy(p+16,A::uuid,16);
            persist::put64(p+32,lo);persist::put64(p+40,hi);
            for(unsigned j=0;s[j];++j)p[56+2*j]=uint8_t(s[j]);
        };
        part(63,"userdata",4573184,begin-1);part(64,"efisp",end,C::mirror-1);
        part(65,"unixnu",begin,end-1);
        fix();
    }
    void fix(){
        using namespace persist;
        for(unsigned i=0;i<2;i++){
            auto h=heads[i];
            memcpy(h,"EFI PART",8);put32(h+8,65536);put32(h+12,92);
            put64(h+24,i?C::backup:1);put64(h+32,i?1:C::backup);
            put64(h+40,6);put64(h+48,C::mirror-1);h[56]=22;
            put64(h+72,i?C::mirror:2);
            put32(h+80,128);put32(h+84,128);put32(h+88,crc32(entries,sizeof entries));
            put32(h+16,0);put32(h+16,crc32(h,92));
        }
    }
    bool issue(const C &c,unsigned phase){
        assert(c.valid(phase));
        ++commands;
        if(failed || (failAt && commands==failAt))return false;
        unsigned d[8]{},w[40]{};
        assert(c.encode(phase,7,d,w));
        assert(__builtin_bswap32(w[3])==c.length*4096 && d[7]==0x180000+c.nr);
        if(c.kind==C::Gpt){
            unsigned char *out=scratch[C::scratch];
            if(c.length==1)memcpy(out,heads[c.lba==C::backup],4096);
            else memcpy(out,entries,16384);
            if(c.lba==C::mirror && (badGpt || (changed && gpts>=4)))out[8799]^=1;
            ++gpts;return true;
        }
        if(c.kind==C::Sync){
            ++syncs;
            if(wrong==syncs)return false;
            for(auto &p:pending)disk[p.first]=p.second;
            pending.clear();return true;
        }
        assert(c.lba>=first && uint64_t(c.lba)+c.length<=end-reserve);
        if(c.length>peak)peak=c.length;
        if(c.write())++writes;
        if(c.kind==C::Header){
            assert(!seals++ && checked==blocks && gpts==8 && c.lba==first && disk.empty());
        }
        unsigned rel=unsigned(c.lba-first);
        for(unsigned i=0;i<c.nr;++i){
            auto r=c.run[i];
            auto p=scratch[r.index];
            if(phase==C::Inspect && r.index!=C::scratch){
                assert(checked==rel);
                checked+=r.pages;
                assert(p[0]==0xa5 && p[r.pages*4096-1]==0xa5);
                if(!stale || rel!=stale)memset(p,0,r.pages*4096);
                for(auto it=disk.lower_bound(rel);it!=disk.end() && it->first<rel+r.pages;++it)
                    memcpy(p+(it->first-rel)*4096,it->second.data(),4096);
                rel+=r.pages;continue;
            }
            for(unsigned j=0;j<r.pages;j++,rel++,p+=4096){
                if(c.inbound()){
                    auto &source=pending.count(rel)?pending:disk;
                    auto &page=source.count(rel)?source.at(rel):zero;
                    memcpy(p,page.data(),4096);
                }else{
                    auto &target=c.kind==C::Cached?pending:disk;
                    if(c.kind!=C::Cached)pending.erase(rel);
                    memcpy(target[rel].data(),p,4096);
                }
            }
        }
        return true;
    }
};
struct Board {
    Medium *m=nullptr;
    unsigned *phase=nullptr;
    bool locked=false;
    bool start(unsigned *p){phase=p;return true;}
    void lock(){assert(!locked);locked=true;}
    void unlock(){assert(locked);locked=false;}
    bool pinned(){return m->owned;}
    uint8_t *buffer(unsigned i){assert(i<C::count);return scratch[i];}
    void progress(uint64_t n){assert(n==m->checked);}
    bool submit(const C *cmd,unsigned n){
        for(unsigned k=0;k<n;++k)if(!m->issue(cmd[k],*phase))return false;
        return true;
    }
};
using Service=DataService<Board>;
static unsigned admit(Medium &m,Service &s,unsigned probe=5,bool allowed=true){
    s.board.m=&m;
    assert(!s.sync() && !s.read(0,1,scratch[0]) && !s.write(1,1,scratch[1],true));
    return s.attach(seed,probe,allowed);
}
static void refusals(){
    for(unsigned i=0;i<15;++i){
        Medium m;Service s;
        if(!i)m.owned=false;
        if(i==1)m.badGpt=true;
        if(i==2)m.disk[0][300]=1;
        if(i==3)m.disk[1][0]=1;
        if(i==4)m.disk[129][4095]=4;
        if(i==5)m.failAt=7;
        if(i==6)m.stale=512;
        if(i==7){m.entries[8192+16]^=1;m.fix();}
        if(i==8){persist::put64(m.entries+62*128+40,first);m.fix();}
        if(i==9)persist::encodeHeader(m.disk[0].data(),pages,seed,1); // no HES seal
        if(i==10){A::seal(m.disk[0].data(),seed);m.disk[0][120]^=1;}
        if(i==11){A::seal(m.disk[0].data(),seed);m.disk[0][24]^=1;}
        if(i==12)m.heads[1][16]^=1;
        unsigned status=admit(m,s,i>=9 && i<12?0:i==13?4:5,i!=14);
        assert(status>A::Resume && !s.mounted() && !s.open(blocks,nullptr,nullptr));
        assert(!s.sync() && !m.seals && !m.writes && !m.syncs && !s.stage(0));
    }
}
struct Seed {
    const uint8_t *find(uint64_t)const{return zero.data();}
    uint64_t bytes=pages*4096;
};
struct Ops {
    Service &s;
    bool read(uint64_t b,unsigned n,void *p){return s.read(b,n,p);}
    bool readv(const DirectRun *in,unsigned n){
        NativeUfsStoreRun r[4]{};
        assert(n<=4);
        for(unsigned i=0;i<n;++i)r[i]={in[i].block,in[i].count,in[i].dst};
        return s.readv(r,n);
    }
    bool write(uint64_t b,unsigned n,const void *p){return s.write(b,n,p,false);}
    bool sync(){return s.sync();}
};
struct Buf {
    std::vector<uint8_t> bytes;
    uint64_t read(uint64_t off,void *p,uint64_t n){
        assert(off+n<=bytes.size());memcpy(p,bytes.data()+off,n);return n;
    }
    uint64_t copy(uint64_t off,const void *p,uint64_t n){
        assert(off+n<=bytes.size());memcpy(bytes.data()+off,p,n);return n;
    }
};
static void cold(Medium &m,unsigned boot){
    Service s;
    assert(admit(m,s,boot?0:5)==(boot?A::Resume:A::Fresh));
    assert(s.mounted() && !s.ready() && !s.open(blocks+1,nullptr,nullptr));
    uint64_t base=0;
    assert(s.open(blocks,&base,nullptr) && base==first && !s.open(blocks,nullptr,nullptr));
    assert(!s.write(0,1,scratch[0],true) && !s.write(128,2,scratch[0],true));
    assert(!s.write(blocks-1,2,scratch[0],false) && !s.read(~0ull,2,scratch[0]));
    assert(!s.stage(C::stages));
    std::vector<uint8_t> bitmap(128*4096),dirty(128);
    persist::Overlay ov{};Ops ops{s};
    assert(ov.open(ops,pages,seed,false,bitmap.data())==persist::Open::Resumed);
    ov.dirty=dirty.data();
    auto commit=[&](uint64_t b,unsigned n){return ov.commitRun(ops,b,n);};
    auto rw=[&](bool write,uint64_t offset,Buf &data){
        uint8_t *extra[]={s.stage(3),s.stage(1),s.stage(9)};
        bool error=false;
        auto n=directDiskIO(Seed{},ov,ops,s.stage(2),64,extra,3,write,offset,data.bytes.size(),data,&error,commit);
        assert(!error && n==data.bytes.size());
    };
    Buf data{std::vector<uint8_t>(1u<<20,0x7d)},part{std::vector<uint8_t>(512,0xe1)};
    if(!boot){
        assert(m.checked==blocks && m.writes==1 && m.seals==1 && m.disk.size()==1);
        rw(true,0,data);rw(true,1024,part);rw(true,Seed{}.bytes-512,part);
        assert(!m.disk.count(1) && !m.disk.count(meta));
        assert(ov.flush(ops));
        assert(m.disk.count(1) && m.disk.count(meta) && m.disk.at(blocks-1)[4095]==0xe1);
    }
    assert(ov.present==257);
    memset(data.bytes.data(),0,data.bytes.size());
    m.peak=0;
    rw(false,0,data);
    assert(m.peak==256);
    for(size_t i=0;i<data.bytes.size();i++)
        assert(data.bytes[i]==(i>=1024 && i<1536?0xe1:0x7d));
    auto signature=m.disk.at(0);
    assert(s.write(blocks-2,1,zero.data(),true));
    assert(m.disk.at(0)==signature);
    if(boot==3){
        m.wrong=m.syncs+1;
        assert(!s.sync() && !s.write(1,1,zero.data(),true) && !s.ready());
    }
    m.pending.clear();
}
static void mapping(){
    using M=DataMap;
    std::vector<uint64_t> tab(M::total*512);
    auto pages=[](unsigned i,unsigned j){return 0x260000000ull+(i*64+j)*8192;};
    assert(M::install(tab.data(),0x140000000,0xbf580000,0x180000000,32768,pages));
    for(unsigned i=0;i<M::mapped;i++)
        assert((tab[M::leaf*512+i]&0xFFFFFF000ull)==pages(i/64,i%64));
    assert(!tab[M::leaf*512+M::mapped] && !tab[9*512-1]);
    for(auto pa:{0ull,0xbf580000ull,0x140000000ull,0x180000000ull,1ull<<36,pages(0,0)}){
        memset(tab.data(),0,tab.size()*8);
        assert(!M::install(tab.data(),0x140000000,0xbf580000,0x180000000,32768,
                   [&](unsigned i,unsigned j){return i+j==5?pa:pages(i,j);}));
        for(unsigned i=0;i<M::leaves;i++)assert(!tab[2*512+M::index+i]);
    }
}
int main(int argc,char **){
    mapping();refusals();
    Medium m;
    if(argc==1)A::seal(m.disk[0].data(),seed);
    if(argc>1)cold(m,0);
    else{
        for(unsigned i=0;i<32;i++)m.disk[1][i]=0xff;
        m.disk[128][4095]=0x80;
        for(unsigned i=0;i<256;i++)m.disk[i+meta].fill(0x7d);
        memset(m.disk[meta].data()+1024,0xe1,512);
    }
    for(unsigned i=1;i<=3;i++)cold(m,i);
    puts(argc>1?"Full 16 GiB+129 blocks, cold x3, partial writes, 1MiB DMA and failure gates OK":
                "HES Data refusal matrix, cold x3, MCQ bounds, S1 and 1MiB DMA OK");
}
