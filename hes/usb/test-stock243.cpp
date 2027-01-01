#include "test-stock-fixture.h"
int main(int argc,char **argv){
    if(argc==2 && !std::strcmp(argv[1],"--sequence")){
        auto emit=[](const char *name,const auto &list){
            for(auto c:list)std::printf("%s %x %x %x\n",name,c.offset,c.mask,c.bits);
        };
        emit("hs",S::highSpeed);emit("ss",S::superSpeed);emit("common",S::common);
        emit("post",S::afterReset);return 0;
    }
    for(unsigned mode=0;mode<4;++mode){
        bool ss=mode&1;
        Board b(ss);
        if(mode&2)b.ref[23]|=1;
        if(mode==3)b.ref[19]|=1;
        assert(b.board.start(11) && !b.board.fault && b.delays==(ss?0:2));
        assert(b.board.sample(false)==(ss?0xfffu:0xbffu));
        assert(b.q[0x808/4]==(ss?0x4200u:0x4009u) && b.q[0x828/4]==0x402);
        assert(b.q[0x810/4]==0x10100042 && b.q[0x830/4]==(ss?0x1000000u:0u));
        assert(b.d[448]==(ss?0x80000005u:0x80000000u));
        assert(b.d[176]==(ss?0x8000401u:0x8040401u) && b.d[68]==0x102005);
        assert(b.d[71]==0x83660000 && b.link[4]==0x7406ad05);
        assert(!b.d[449] && b.d[128]==256 && !b.d[64] && b.d[65]==0x48ad);
        assert(b.ref[23]==0x25 && b.ref[19]==0x21u);
        b.clean();
        b.d[449]=1u<<30;
        assert(b.board.sample(false)==(ss?0xfffu:0xbffu));
        b.d[449]=0;
        if(mode&2)b.d[128]|=64;
        assert(b.board.finishReset() && b.board.sample(true)==(ss?0xfffu:0xbffu));
        assert(b.d[449]==0x10f00000 && b.d[64]==14 && b.d[65]==0x4ead);
        assert(b.d[68]==0x102005 && b.d[128]==0 && !(b.d[176]&1));
        assert(b.d[448]==(ss?0x80400005u:0x80400000u));
        b.clean();
    }
#ifdef HES_USB_DUAL_ROLE
    for(unsigned ss=0;ss<=1;ss++)for(unsigned mode=16;mode<=24;mode++){
        Board b(ss);
        b.mode=mode;
        const bool ok=b.board.start(11,true);
        if(mode<18){
            if(!ok)std::fprintf(stderr,"USB mode=%u ss=%u %08X\n",mode,ss,b.board.fault);
            assert(ok && !b.board.fault && b.board.parked && b.settles==(mode==17));
        }else{
            assert(!ok && (b.board.fault&0xfffff000)==0xc0108000u && (b.board.fault&4095));
            assert(b.q[0x828/4]==0x400 && b.d[68]==0x102004 && !b.board.parked);
        }
        assert(b.ref[21]==0x12345678 && !(b.q[0x810/4]&(1u<<20)));
    }
#endif
    // Exercise the exact post-DCFG guard. Neither drift in any other
    // register nor a real transfer appearing during the wait can pass.
    for(unsigned ss=0;ss<=1;ss++){
        for(unsigned mode=9;mode<=15;mode++){
            Board b(ss);
            assert(b.board.start(11) && b.board.finishReset());
            b.mode=mode;
            if(mode==11 || mode==15)b.d[451]&=~(1u<<22);
            const Board before=b;
            const bool ok=b.board.postResetIdle(45);
            assert(ok==(mode==9 || mode==11));
            if(ok)assert(!b.board.fault && b.settles==1 && b.board.idle());
            else{
                assert((b.board.fault&0xfffff000)==0xc02d8000u && (b.board.fault&0xfff));
                assert(b.settles==((mode==10 || mode==15)?8u:mode==14?0u:1u));
            }
            if(mode==12)assert(b.d[256]==0x3000 && (b.board.fault&256));
            if(mode==13)assert((b.d[449]>>31) && (b.board.fault&4));
            assert(!std::memcmp(b.q,before.q,sizeof b.q));
            for(unsigned i=0;i<1024;i++)if(i!=451 && i!=256 && i!=449 && i!=448)
                assert(b.d[i]==before.d[i]);
        }
    }
    for(unsigned fault=0;fault<=23;fault++){
        Board b;
        unsigned rep=11;
        switch(fault){
            case 0:b.board.ref=nullptr;break;
            case 1:b.eud[0]=1;break;
            case 2:b.gcc[1]=0;break;
            case 3:b.aux[6]=0;break;
            case 4:b.d[449]=1u<<30;break;
            case 5:b.d[456]=1;break;
            case 6:b.d[256]=4096;break;
            case 7:b.d[451]=0;break;
            case 8:b.d[515]=0x400;break;
            case 9:b.combo[0]|=2;break;
            case 10:b.combo[7]=1;break;
            case 11:b.pcs[0xe44/4]=3;break;
            case 12:rep=10;break;
            case 13:b.m31[0x50/4]=2;break;
            case 14:b.link[4]=~0u;break;
            case 15:b.ref[23]=~0u;break;
            case 16:b.q[0x830/4]=1u<<24;break;
            case 17:b.d[128]=64;break;
            case 18:b.d[176]=1u<<17;break;
            case 19:b.d[72]=0;break;
            case 20:b.d[80]=0;break;
            case 21:b.q[0x808/4]|=1;break;
            case 22:b.board.link=nullptr;break;
            case 23:b.d[450]=1;break;
        }
        Board saved=b;
        assert(!b.board.start(rep) && b.board.fault>>24==0xc0);
        assert(!std::memcmp(b.d,saved.d,sizeof(b.d)) && !std::memcmp(b.q,saved.q,sizeof(b.q)));
        assert(!std::memcmp(b.ref,saved.ref,sizeof(b.ref)) && !std::memcmp(b.link,saved.link,sizeof(b.link)));
    }
    for(unsigned fault=1;fault<=6;++fault){
        Board b;b.mode=fault;
        assert(!b.board.start(11) && b.board.fault && (b.d[449]==0)==(fault!=3));
        if(fault<4)assert(b.delays==(fault==3?2:1) && b.d[68]==0x102004);
        b.clean();
    }
    {
        Board b;b.mode=8;
        assert(b.board.start(11) && b.delays==2 && b.board.finishReset());
    }
    for(unsigned fault=0;fault<6;++fault){
        Board b;assert(b.board.start(11));
        if(!fault)b.d[449]=1u<<30;
        if(fault==1)b.d[449]=1u<<31;
        if(fault==2)b.d[456]=1;
        if(fault==3)b.d[258]=0x1000;
        if(fault==4)b.d[451]=0;
        if(fault==5)b.mode=7;
        assert(!b.board.finishReset() && b.board.fault);
        assert(!b.d[64] && b.d[65]==0x48ad && b.d[128]==256);
    }
    return 0;
}
