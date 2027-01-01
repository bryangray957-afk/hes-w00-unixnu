struct DataController:StreamMock {
    uint64_t active=0,address[64]{};
    unsigned which[64]{},status=0,reads=0,writes=0,syncs=0,order=0,residualMode=0;
    bool timeout=false;
    void wr(unsigned a,unsigned v){
        if(a<0x21000 || a>=0x21a00 || (a&255)!=4){Mock::wr(a,v);return;}
        unsigned b=a-4,q=(b-0x21000)/256;
        assert(v==((rd(b)+32)&511));
        auto d=ring(CanoeMcq::sq(q))+rd(b)/4;
        uint64_t addr=uint64_t(d[4])|(uint64_t(d[5])<<32);
        auto c=command(addr);
        auto p=reinterpret_cast<unsigned char *>(c);
        unsigned tag=p[3],nr=d[7]&65535;
        assert(tag<64 && !(active&(1ull<<tag)));
        assert(d[6]==0x80010 && d[2]==15 && p[0]==1 && !p[2] && !c[8] && !c[9]);
        if(nr>2)assert(tag<16 && addr==extension+16384+640*tag);
        unsigned bytes=0;
        for(unsigned i=0;i<nr;i++){
            auto prd=c+24+4*i;
            uint64_t bus=uint64_t(prd[0])|(uint64_t(prd[1])<<32);
#ifdef HES_ROOT_STAGE
            uint64_t firstBus=uint64_t(c[24])|(uint64_t(c[25])<<32);
            if(firstBus<C::bus){
                assert(C::inClient(firstBus,__builtin_bswap32(c[3])/4096) && bus==firstBus+i*C::stride);
            }else
#endif
            assert(bus>=C::bus && bus<C::address(C::count) && !(bus%(256*1024)));
            assert(!prd[2] && prd[3]<C::stride && !((prd[3]+1)&4095));
            bytes+=prd[3]+1;
        }
        assert(bytes==__builtin_bswap32(c[3]) && bytes/4096==p[23]*256u+p[24]);
        if(p[16]==0x35){
            assert(!p[1] && d[0]==0x01000000 && !nr && !bytes);++syncs;
        }else if(p[16]==0x28){
            assert(p[1]==64 && d[0]==0x05000000 && !p[17]);++reads;
        }else{
            assert(p[16]==0x2a && p[1]==32 && d[0]==0x03000000 && (p[17]==0 || p[17]==8));
            ++writes;
        }
        address[tag]=addr;which[tag]=q;active|=1ull<<tag;
        reg[b/4]=reg[a/4]=v;
    }
    void wait(unsigned,bool=false,unsigned=0){
        if(timeout)return;
        assert(active);
        unsigned id=__builtin_ctzll(active);
        active&=~(1ull<<id);
        unsigned q=which[id],b=CanoeMcq::op(q);
        auto c=command(address[id]),e=ring(CanoeMcq::cq(q))+rd(b+132)/4;
        e[0]=unsigned(address[id])+q;e[1]=unsigned(address[id]>>32);
        e[4]=bad==4;
        c[8]=0x21|((id^(bad==5))<<24);
        c[9]=status<<24;
        if(residualMode && c[3]){
            if(residualMode!=15)c[8]|=residualMode==13?0x4000u:0x2000u;
            c[11]=residualMode==12?__builtin_bswap32(4096u):residualMode==14?0:c[3];
        }
        if(bad==6)c[11]=1;
        reg[(b+132)/4]=(rd(b+132)+32)&511;
        reg[(b+192)/4]=1;reg[8]|=CanoeMcq::event;
        ++order;
    }
};
struct DataFeed {
    CanoePool p{};
    unsigned errors=0,retries=0,finished=0;
    unsigned pop(CanoePool::Job &j){
        auto id=p.take();
        if(id<p.slots)j=p.job[id];
        return id;
    }
    void dataError(unsigned,unsigned code){assert(code==2);++errors;}
    bool refused(unsigned){++retries;return true;}
    void ready(unsigned id){
        assert(p.job[id].state==p.Active);
        p.finish(id,p.slots,true);p.release(id);
        ++finished;
    }
};
