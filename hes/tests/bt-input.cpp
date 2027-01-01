// H4 producer receives UART chunks. The reader can consume complete events
// before a following packet arrives, including across the physical wrap.
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>
#include "HesBtInput.h"
#define BT_TTY_FIFO HES_BT_RING
#define MIN(a,b) std::min<unsigned>((a),(b))
#include "bt-fifo.inc"
#undef MIN
using Frame=std::vector<uint8_t>;
static uint8_t ring[HES_BT_RING];
static unsigned head,len;
static uint64_t discarded;
static hes_bt_input parser;
static void reset(unsigned offset=0){
    head=offset;len=0;discarded=0;parser={};
}
static unsigned input(const Frame &f,unsigned first,unsigned n,bool available=true){
    assert(first+n<=f.size());
    unsigned used=hes_bt_receive(&parser,ring,head,&len,f.data()+first,n,available,&discarded);
    assert(used<=n && len<=HES_BT_RING);
    return used;
}
static void all(const Frame &f){
    assert(input(f,0,unsigned(f.size()))==f.size());
}
static void read(const Frame &frame){
    assert(len>=frame.size());
    Frame got(frame.size());
    bt_tty_fifo_get(ring,&head,&len,got.data(),unsigned(got.size()));
    assert(got==frame);
}
static Frame acl(unsigned n){
    Frame f={2,3,0x20,uint8_t(n),uint8_t(n>>8)};
    for(unsigned k=0;k<n;++k)f.push_back(uint8_t((k+1)*17));
    return f;
}
int main(){
    const Frame evt={4,0x0e,4,1,3,12,0},adv={4,0x3e,5,2,0,0,0,0},ext={4,0x3e,4,13,0,0,0};
    const Frame link={4,0x3e,1,1},empty={4,0x3e,0},hid={2,1,0x20,4,0,4,0x3e,1,13};
    const Frame iso={5,0xa0,1,4,0xc0,4,0x3e,1,2},sco={3,1,0,2,1,2},cmd={1,3,12,0};
    const Frame large=acl(65535);
    reset();
    all({0,0xfc,0xfd,0xfe,0xff});
    assert(!len && discarded==5);
    const Frame opaque={2,1,0x20,5,0,0,0xfc,0xfd,0xfe,0xff};
    all(opaque);all(evt);read(opaque);read(evt);
    assert(!len && discarded==5);
    unsigned splits=0;
    for(auto f:{evt,adv,ext,link,empty,hid,iso,sco,cmd,acl(1024)}){
        for(unsigned cut=0;cut<f.size();++cut){
            reset(HES_BT_RING-2);
            all(evt);
            assert(input(f,0,cut)==cut);
            assert(len==evt.size());
            read(evt);assert(!len);
            assert(input(f,cut,unsigned(f.size())-cut)==f.size()-cut);
            read(f);
            assert(!len && !parser.staged && !discarded);
            ++splits;
            if(!cut)continue;
            assert(input(f,0,cut)==cut);
            hes_bt_flush(&parser);head=len=0;
            assert(input(f,cut,unsigned(f.size())-cut)==f.size()-cut);
            assert(!len && discarded==f.size());
            all(evt);read(evt);
            assert(!parser.staged);
        }
    }
    reset(HES_BT_RING-22);
    auto fill=acl(50322);all(fill);
    for(unsigned i=0;i<8000;i++){
        const Frame &event=i%2?adv:ext;
        for(unsigned k=0;k<event.size();k++)assert(input(event,k,1)==1);
    }
    assert(parser.shed==8000 && !parser.events && !parser.advertisements && len==fill.size());
    all(hid);all(link);all(empty);all(evt);
    read(fill);read(hid);read(link);read(empty);read(evt);
    assert(!len && parser.events==3 && parser.acl==2);
    all(ext);read(ext);assert(parser.events==4 && parser.advertisements==1);
    reset();
    all(large);all(evt);all(evt);all(evt);
    unsigned took=input(large,0,unsigned(large.size()));
    assert(took==4 && parser.full==1 && len==large.size()+3*evt.size());
    assert(!input(large,took,1));
    read(large);
    for(unsigned i=took;i<large.size();){
        unsigned span=std::min<unsigned>(37,unsigned(large.size())-i);
        assert(input(large,i,span)==span);i+=span;
    }
    read(evt);read(evt);read(evt);read(large);
    Frame mixed;
    for(auto &f:{evt,hid,adv,ext,iso,cmd,link})mixed.insert(mixed.end(),f.begin(),f.end());
    all(mixed);read(mixed);
    for(unsigned i=0;i<1000;i++){
        assert(input(mixed,0,2,false)==2);
        assert(input(mixed,2,unsigned(mixed.size()-2))==mixed.size()-2);
        read(Frame(mixed.begin()+evt.size(),mixed.end()));
    }
    assert(discarded==evt.size()*1000);
    printf("HES Hamilton H4 %u splits, wrap, reopen, 8000 LE reports, control reserve, 65535-byte ACL OK\n",splits);
}
