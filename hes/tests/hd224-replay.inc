// MMIO stand-in. Only brightness packets reach this fixture.
constexpr unsigned hd120[15]={},hd60[13]={};
#include "../display/hd224.h"
struct HdBus {
    MapWin host{nullptr,1};
    bool runtime=true,ours=true;
    unsigned regs[256]{},triggered=0,postpone=0,lose=0,stall=0,words=0,packet[2]{};
    unsigned sent=0,last=~0u,delay=0,writes=0;
    HdBus(){
        regs[1]=0x1f5;
        regs[0x3c/4]=0x14000000;
        regs[0x84/4]=4;
        regs[0x4c/4]=12;
        regs[0x110/4]=0x500;
    }
    bool owned(){return ours;}
    bool open(){return ours;}
    void record(const char*,unsigned,unsigned,unsigned){}
    void delayUs(unsigned t){delay+=t;}
    unsigned read(unsigned reg){assert(reg<1024 && !(reg&3));return regs[reg/4];}
    void write(unsigned reg,unsigned value){
        assert(ours && !regs[2]);
        ++writes;
        if(reg==0x17c){assert(words<2);packet[words++]=value;return;}
        if(reg==0x110){assert(value==1 && (regs[reg/4]&1));regs[reg/4]=0x500;return;}
        if(reg==0x90){
            assert(words==2 && value==1 && regs[0x15c/4]==hd224::fifoControl);
            if(regs[0x4c/4]==8){
                assert(packet[0]==0xc0390003 && (packet[1]&0xff0000ff)==0xff000051);
                last=((packet[1]>>16)&255)|(packet[1]&0xff00);++sent;
            }else assert(regs[0x4c/4]==4 && packet[0]==0x801500fe && !packet[1]);
            words=0;++triggered;
            if(lose!=triggered)regs[0x110/4]|=1;
            if(postpone==triggered)regs[2]=5;
            return;
        }
        assert(reg==0x4c || reg==0x15c || reg==0x1ec);
        regs[reg/4]=value;
        if(reg==0x4c && value==12 && stall && stall==triggered)regs[2]=5;
    }
};
