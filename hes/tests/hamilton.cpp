// Exercise the real downloader with split, interleaved and delayed HCI events.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <fstream>
#include <algorithm>
#include "HesHamilton.h"
static unsigned native_bt_stats[16],clockMs,readSize,packets,scenario;
static unsigned sent;
static std::vector<uint8_t> file,rx;
static uint64_t nowMs(){return clockMs;}
static void IODelay(unsigned){++clockMs;}
static void IOSleep(unsigned n){clockMs+=n;}
static unsigned uartRxDrain(uintptr_t,uint8_t *out,unsigned cap){
    unsigned n=std::min<unsigned>(std::min(readSize,cap),rx.size());
    if(n){memcpy(out,rx.data(),n);rx.erase(rx.begin(),rx.begin()+n);}
    return n;
}
static bool uartTxBytes(uintptr_t,const uint8_t *p,unsigned n){
    assert(n>6 && n<=249 && p[0]==1 && p[1]==0 && p[2]==0xfc && p[3]==n-4 && p[4]==0x1e && p[5]==n-6);
    assert(sent+n-6<=file.size() && !memcmp(p+6,file.data()+sent,n-6));
    if(scenario==1)return false;
    ++packets;sent+=n-6;
    if(sent==file.size() || file[0]==2){
        static const uint8_t stale[]={0xfd,4,0xe,5,1,0,0xfc,0x10,0x1e,4,0xe,5,1,0,0xfc,0,0x19};
        static const uint8_t ok[]={4,0xe,5,1,0,0xfc,0,0x1e};
        rx.insert(rx.end(),stale,stale+sizeof stale);
        if(scenario==2)return true;
        if(scenario==3)rx.insert(rx.end(),{4,0x10,1,3});
        rx.insert(rx.end(),ok,ok+sizeof ok);
    }else if(readSize>=8 && scenario!=4){
        rx.insert(rx.end(),{4,0xe,5,1,0,0xfc,0x11,0x1e});
    }
    return true;
}
#include "../daily/HesBtTransfer.inc"
static void check(bool nvm,unsigned chunk,unsigned fault){
    readSize=chunk;scenario=fault;
    rx.clear();clockMs=sent=packets=0;
    file.assign(nvm?10140:280368,0);
    unsigned bytes=file.size()-4;
    file[0]=nvm?2:1;file[1]=bytes;file[2]=bytes>>8;file[3]=bytes>>16;file[14]=3;
    uint32_t segments=0;
    uint8_t status=0;
    auto run=[&](){return sendTlvBlob(0,file.data(),file.size(),nvm,segments,status);};
    file[1]^=1;assert(!run() && !packets);file[1]^=1;
    if(!nvm){file[14]=0;assert(!run() && !packets);file[14]=3;}
    if(scenario==0 || scenario==4){
        assert(run() && segments==(file.size()+242)/243 && packets==segments && !status && sent==file.size());
    }else assert(!run() && clockMs<2200);
}
static void nvmLayout(){
    // Factory format, including bit 0 of each of the first two bytes of tag 27.
    std::vector<uint8_t> board(4);
    auto tag=[&](unsigned id,unsigned size){
        unsigned at=board.size();
        board.resize(at+12+size);board[at]=id;board[at+2]=size;
        return at+12;
    };
    auto addr=tag(2,6),hci=tag(17,6),sleep=tag(27,12);
    board[0]=2;board[1]=board.size()-4;
    board[addr+5]=10;board[addr]=7;
    board[hci]=0x15;board[hci+1]=0x11;board[sleep]=board[sleep+1]=1;
    auto expected=board;
    expected[sleep+1]=0;
    uint8_t address[6]={};
    assert(hes::hamiltonUart(board.data(),board.size(),0x11,address) && board==expected);
    assert(address[0]==10 && address[5]==7);
    expected[hci+1]=0;
    assert(hes::hamiltonUart(board.data(),board.size(),0,nullptr) && board==expected);
    assert(!hes::hamiltonUart(board.data(),board.size(),17+1,address) && board==expected);
    for(unsigned offset:{addr-10,hci-10,sleep-10,hci-12,sleep-12}){
        auto bad=board;
        bad[offset]=2;
        auto saved=bad;
        assert(!hes::hamiltonUart(bad.data(),bad.size(),0x11,address) && bad==saved);
    }
    for(unsigned n=0;n<board.size();n++)assert(!hes::hamiltonUart(board.data(),n,0x11,address));
}
int main(int argc,char **argv){
    nvmLayout();
    if(argc==2){
        std::ifstream f(argv[1],std::ios::binary);
        assert(f);
        std::vector<uint8_t> blob((std::istreambuf_iterator<char>(f)),{});
        auto expected=blob;
        assert(hes::hamiltonUart(blob.data(),blob.size(),0x11,nullptr));
        unsigned edits=0;
        for(unsigned i=0;i<blob.size();i++)if(expected[i]!=blob[i]){
            assert(i>=13 && expected[i-13]==27 && expected[i-12]==0 && expected[i-11]==12);
            assert(expected[i]==1 && blob[i]==0);
            ++edits;
        }
        assert(edits==1);
        puts("HES .117 Hamilton UART layout, one volatile bit, all remaining bytes preserved OK");
    }
    for(unsigned i=1;i<=64;++i)for(unsigned f=0;f<=4;++f)for(bool nvm:{false,true})check(nvm,i,f);
    hes::HamiltonEvents s{};
    uint8_t data[258]={4,0xff,255,4,0xe,5,1,0,0xfc,0,0x1e};
    s.feed(data,258,0x1e);assert(!s.accepted && !s.used);
    uint8_t addr[]={4,0xe,10,1,9,16,0,6,5,4,3,2,10};
    uint8_t wrong[]={4,0xe,4,1,3,12,0};
    uint8_t output[6]={};
    for(unsigned index=0;index<=sizeof addr;index++){
        hes::ControllerReply reply{};
        reply.feed(data,20,0x1009,13);
        assert(!reply.complete && !reply.fault && reply.used==20);
        reply.feed(data+20,sizeof data-20,0x1009,13);
        reply.feed(wrong,sizeof wrong,0x1009,13);
        assert(!reply.complete && !reply.used && !reply.fault);
        reply.feed(addr,index,0x1009,13);
        reply.feed(addr+index,sizeof addr-index,0x1009,13);
        assert(reply.complete && !reply.fault && hes::controllerAddress(reply.frame+7,output));
        assert(output[0]==10 && output[1]==2 && output[5]==6);
    }
    addr[12]=11;
    assert(!hes::controllerAddress(addr+7,output) && output[0]==10);
    addr[6]=5;
    hes::ControllerReply denied{};
    denied.feed(addr,sizeof addr,0x1009,13);
    assert(!denied.complete && denied.fault);
    uint8_t fatal[]={4,0x10,1,0};
    hes::ControllerReply err{};
    err.feed(fatal,sizeof fatal,0x1009,13);
    assert(!err.complete && err.fault);
    puts("HES Hamilton firmware + NVM, 640 transfer cases, progress reports, late/wrong/absent completions and hardware errors OK");
}
