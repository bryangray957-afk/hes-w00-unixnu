// SPDX-License-Identifier: BSD-2-Clause-Patent
#define HES_USB_DUAL_ROLE 1
#include "../usb/HesRoleCore.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace hesusb;
struct Sim {
    alignas(4096) uint32_t host[8192]{},phy[3072]{},q[1024]{},d[1024]{};
    uint32_t link[16]{},gcc[38]{},domain[8]{},
             ref[24]{},m31[128]{},eud[1]{},pin[2]{};
    Stock243 board{d,q,link,ref,m31,eud,{gcc,domain,q,phy+1024,phy},false,step,delay};
    Qmp qmp{phy,domain,gcc,pin};
    enum Mode {Normal, Hung, HangNext, BadStart, MaskLane, MaskHung, Flip, Drop, BadRestore, GateStuck, DelayedFlag, AutoGate, StuckMux, StuckDevice, StuckHost, StuckHalt};
    Mode mode=Normal;
    unsigned pulses=0,programmed=0,roleWait=0,hostWait=0,deviceWait=0;
    unsigned signalCount=0,signal[16]{};
    bool traceSignals=false;
    // After DCFG.DEVADDR is cleared, allow postResetIdle its first pair
    // of snapshots. Exercise changes during the *next* ownership check.
    unsigned disturbed=0,afterAddress=0;
    unsigned udeviceResets=0,gateWaits=0,bulkWait=0;
    unsigned resetWrites=0,resetWait=0,notReady=0,loseRole=0;
    unsigned pipeGap=0,intervene=0,lateCmd=0;
    unsigned idGap=0,idValue=0,clocksLost=0;
    bool resetting=false,fatalHost=false;
    bool deviceOnly=false;
    static inline Sim *hw;
    static void step(){
        auto &s=*hw;
        if(s.intervene && !--s.intervene)s.host[8]=s.lateCmd;
        // A cold PHY with an unchanged peripheral role must not get a
        // second global or PHY reset. Check every write, not only delays.
        if(s.deviceOnly){
            assert(!(s.d[68]&(1u<<11)));
            assert(!((s.d[128]|s.d[176])&(1u<<31)));
        }
        if(s.traceSignals){
            assert(s.q[0x810/4]&(1u<<28));
            const unsigned v=((s.q[0x810/4]>>20)&1)|((s.q[Qmp::ssPresent]>>23)&2);
            if(!s.signalCount || s.signal[s.signalCount-1]!=v){
                assert(s.signalCount<16);s.signal[s.signalCount++]=v;
            }
        }
        if(s.d[449]&(1u<<30))++s.udeviceResets;
        if(s.mode!=StuckDevice)s.d[449]&=~(1u<<30);
        if((s.d[68]&0x3000)==0x1000 && s.mode!=StuckHalt){
            if((s.host[8]&2) && !s.resetting){s.resetting=true;++s.resetWrites;}
            if(s.mode!=StuckHost && !s.resetWait){
                s.host[8]&=~2u;
                s.resetting=false;
            }
            s.host[9]=((s.host[8]&1)?0u:1u)|(s.notReady?0x800u:0u)|(s.fatalHost?0x1000u:0u);
        }
        if(s.domain[0]&1){
            ++s.pulses;
            // Only a new QMP reset clears the previous receiver's loss
            // of lock. A real lock failure on this new link stays Hung.
            if(s.disturbed==2)s.disturbed=0;
            if(s.mode==HangNext)s.mode=Hung;
            // A resumed lane starts with a fresh PHY reset, not by
            // reusing the PCS fields of the retired connection.
            s.phy[Qmp::sw]=1;s.phy[Qmp::pwr]=0;s.phy[Qmp::start]=0;
        }
        if(s.phy[0x1000/4]){
            if(s.mode==Drop)s.gcc[26]=0;
        }
        if(s.mode==MaskLane || s.mode==MaskHung){
            // GPIO60 selects one USB pair. The other pair cannot be
            // used to decide readiness of the shared PCS.
            const unsigned first=s.pin[1]?0x1400:0x1800;
            for(unsigned i=first/4;i<(first+0x400)/4;++i)s.phy[i]=0;
        }
        if(s.mode==BadStart && s.phy[Qmp::start]==3)s.phy[Qmp::start]=0;
        if(!(s.gcc[28]&1)){
            if(s.mode==DelayedFlag || s.mode==GateStuck)s.gcc[28]=0;
            else if(s.mode==AutoGate)s.gcc[28]=2;
            else s.gcc[28]=0x80000000u;
            // After power-down the PCS block need not mirror writes.
            s.phy[Qmp::sw]=s.phy[Qmp::pcs]=s.phy[Qmp::start]=~0u;
        }else if(s.phy[Qmp::start]==3 && s.phy[Qmp::pwr]){
            ++s.programmed;
            if(s.mode==Flip)s.pin[1]=1;
            const bool stuck=s.mode==Hung || s.mode==MaskHung;
            s.phy[Qmp::pcs]=stuck?64:0;
            s.gcc[28]=stuck?0x80000001:1;
        }
        if((s.gcc[28]&1) && s.phy[Qmp::sw] && !s.phy[Qmp::pwr] && s.mode!=BadRestore){
            s.phy[Qmp::pcs]=64;
            s.gcc[28]=0x80000001;
        }
        if(s.mode==AutoGate)s.gcc[28]|=2;
        if(s.pipeGap && (s.resetting || s.resetWrites))s.gcc[28]|=0x80000000u;
        if(s.disturbed && !(s.d[448]&0x3f8) && ++s.afterAddress>3){
            if(s.disturbed==1)s.d[451]^=0x3fffffu; // HALT stays set
            if(s.disturbed==2 && s.board.ss && s.phy[Qmp::pwr])s.phy[Qmp::pcs]^=0x40u;
            if(s.disturbed==3)s.d[451]&=~(1u<<22);
            if(s.disturbed==4)s.d[256]=4096;
            if(s.disturbed==5)s.d[527]|=0x400;
            if(s.disturbed==6)s.d[451]=~0u;
            if(s.disturbed==7)s.ref[19]&=~1u;
            if(s.disturbed==8)s.phy[0]=2;
            if(s.disturbed==9)s.d[449]|=1u<<31;
        }
        // Accessing controller registers while the source is stopped must
        // not be needed even for the error path.
        if(s.mode==StuckMux && (s.q[Qmp::select]&256))s.q[Qmp::select]|=9;
        s.d[72]=(s.q[Qmp::select]&256)?~0u:0x33313130;
        if(s.idGap && s.resetWrites)s.d[72]=s.idValue;
    }
    static void delay(unsigned us){
        auto &s=*hw;
        if(us==1000){
            if(s.pipeGap && s.resetWrites)--s.pipeGap;
            if(s.idGap && s.resetWrites)--s.idGap;
            if(s.clocksLost && s.resetWrites && !--s.clocksLost)s.gcc[10]=0;
            if(s.loseRole && !--s.loseRole)s.d[68]=(s.d[68]&~0x3000u)|0x2000;
            if(s.resetting && s.resetWait)--s.resetWait;
            if(s.notReady)--s.notReady;
        }
        if(us==1000 && s.bulkWait && !--s.bulkWait)s.d[523]=s.d[527]=0;
        if(us==10){
            ++s.gateWaits;
            assert((s.q[Qmp::select]&0x109u)==9 && !(s.gcc[29]&3));
            if(s.mode==GateStuck)s.gcc[28]|=1;
        }
        if(us==50000){
            assert(s.d[68]&(1u<<11));
            bool asserted=(s.roleWait++%2)==0;
            assert(bool(s.d[128]>>31)==asserted);
            assert(bool(s.d[176]>>31)==(asserted && s.board.ss));
            assert(!(s.d[449]&0xc0000000) && !s.d[256] && !s.d[259]);
        }else if(us==20000 && (s.d[68]&0x3000)==0x2000){
            assert(!s.board.parked && !(s.d[449]&0xc0000000));
            ++s.deviceWait;
        }else if(us==20000){
            assert((s.d[68]&0x3800)==0x1000 && s.roleWait%2==0);
            ++s.hostWait;
        }
        step();
    }
    explicit Sim(bool deferred=false,bool inherited=false){
        hw=this;
        host[0]=0x01100020;host[1]=(2<<24)|(3<<8)|16;host[4]=1;host[9]=1;
        gcc[1]=0xfa22f800;domain[6]=0xfa222800;
        gcc[6]=gcc[36]=gcc[37]=0x08000001;
        gcc[10]=gcc[11]=gcc[26]=gcc[27]=1;gcc[28]=0x80000001;gcc[29]=2;
        d[68]=0x102004;d[72]=0x33313130;d[80]=0x4020400a;d[83]=2;
        d[451]=0x420004;d[448]=0x80000005;d[176]=0x40001;
        d[71]=0x2060000;d[65]=0x48ad;link[4]=0x74a2ad88;
        d[0x12c/4]=0x1891;link[9]=0x801020;
        q[0x810/4]=0x10000042;q[Qmp::select]=0x4200;q[0x828/4]=0x400;
        ref[21]=0x12345678;ref[19]=0x20;ref[23]=0x24;
        phy[0]=1;phy[1]=1;phy[Qmp::sw]=1;phy[Qmp::pcs]=64;
        m31[0x54/4]=0x6b;m31[0x3c/4]=1;m31[0x64/4]=7;m31[0xb8/4]=1;
        if(inherited){
            board.ss=true;gcc[28]=1;q[Qmp::ssPresent]=1u<<24;
            phy[1]=0;phy[2]=1;phy[Qmp::sw]=0;phy[Qmp::pwr]=1;
            phy[Qmp::pcs]=0;phy[Qmp::start]=3;phy[4]=2;
        }
        traceSignals=deferred;
        assert(board.start(11,deferred));
        if(!deferred)assert(board.finishReset());
    }
    ~Sim(){
        assert(ref[21]==0x12345678 && !eud[0]);
        assert(!(q[Qmp::select]&256) && !domain[0] && !domain[2]);
    }
};
#ifndef HES_USB_ROLE_FIXTURE
int main(int argc,char **){
    if(argc==4){
        // Input state matched by usb-stock-role.py. Preserve unrelated bits,
        // including a retry-disable bit that may already have been set.
        for(unsigned rev:{0x3136302au,0x31373029u,0x3137302au,0x3139302au,0x3230302au})
        for(unsigned g3:{0x87002004u,0x87012004u}){
            Sim s;RoleCore core{s.board,s.qmp,s.host};
            assert(s.qmp.selectSpeed(s.board,true) && core.resetDevice());
            s.d[0x1a0/4]=rev;
            s.d[71]=0x8d675e01;s.d[0x60c/4]=g3;s.link[4]=0xab12cd78;
            assert(core.enter());
            printf("%u %u %u %u\n",rev,s.d[71]&0xe00000u,s.d[0x60c/4],s.link[4]);
            assert(core.halt() && core.leave());
            assert(s.d[71]==0x8d675e01 && s.d[0x60c/4]==g3 && s.link[4]==0xab12cd78);
        }
        return 0;
    }
    for(bool firmwareSS:{false,true})for(bool wantSS:{false,true})for(bool flip:{false,true}){
        Sim s(true,firmwareSS);RoleCore core{s.board,s.qmp,s.host};
        if(firmwareSS)s.gcc[29]=0;
        s.pin[1]=flip;
        assert(s.board.parked && s.board.deviceSession(false));
        s.d[128]|=0x140;s.d[176]|=1u<<17;
        s.d[523]=s.d[527]=0x400;s.bulkWait=3;
        assert(s.qmp.selectSpeed(s.board,wantSS) && s.board.ss==wantSS);
        assert(!s.bulkWait && !(s.d[128]&0x140) && !(s.d[176]&(1u<<17)));
        const bool cold=s.board.comboOwned;
        s.deviceOnly=true;
        const unsigned before=s.udeviceResets;
        assert(core.resetPeripheral() && !s.qmp.trained);
        assert(!s.roleWait && s.udeviceResets==before+1);
        assert(core.resetPeripheral() && !s.roleWait && s.udeviceResets==before+2);
        s.deviceOnly=false;
        for(unsigned i=0;i<s.signalCount;i++)assert(!(s.signal[i]&1));
        assert(!s.signal[s.signalCount-1]);
        assert(core.startPeripheral() && s.signal[s.signalCount-1]==(wantSS?3u:1u));
        if(cold){
            assert(s.board.deviceSession(false) && s.qmp.selectSpeed(s.board,false));
            assert(!(s.gcc[28]&1) && (s.gcc[29]&3)==2 && s.board.phySuspended);
        }
    }
    for(unsigned fault=0;fault<7;++fault){
        Sim s(true);RoleCore core{s.board,s.qmp,s.host};
        assert(s.qmp.selectSpeed(s.board,true) && s.qmp.trained);
        s.deviceOnly=true;
        if(fault==0)s.d[451]&=~(1u<<22);
        if(fault==1)s.d[523]=0x400;
        if(fault==2)s.q[Qmp::ssPresent]|=1u<<24;
        if(fault==3)s.d[256]=0x4000;
        if(fault==4)s.d[68]^=0x3000;
        if(fault==5)s.mode=Sim::Hung;
        if(fault==6)s.mode=Sim::StuckDevice;
        assert(!core.resetPeripheral() && s.qmp.trained && !s.roleWait);
        assert(core.failure==(fault==6?2u:22u));
        assert((s.udeviceResets!=0)==(fault==6));
        assert(s.board.parked && !(s.q[0x810/4]&(1u<<20)));
    }
    for(unsigned fault=0;fault<9;++fault){
        Sim s(true);
        if(fault==0)s.d[523]=0x400;
        if(fault==1)s.d[527]=0x400;
        if(fault==2)s.d[527]=~0u;
        if(fault==3)s.ref[19]&=~1u;
        if(fault==4)s.phy[0]=2;
        if(fault==5)s.d[259]=4;
        if(fault==6)s.d[449]=1u<<31;
        if(fault==7)s.q[0x810/4]|=1u<<20;
        if(fault==8)s.d[451]=~0u;
        assert(!s.qmp.selectSpeed(s.board,true) && s.qmp.error==Qmp::Handoff);
        constexpr unsigned errors[]={0x2810,0x2820,0x2001,0x3002,0x3003,0x2040,0x2004,0x3005,0x2001};
        assert(s.qmp.speedFailure()==(0xe60e0000u|errors[fault]));
        assert(!s.pulses && !s.udeviceResets && s.board.parked);
    }
    for(bool ownedByDisplay:{false,true}){
        Sim s(true,true);
        s.disturbed=2;s.afterAddress=4; // inherited PCS loses receiver lock
        if(ownedByDisplay)s.phy[0]=3;
        assert(s.qmp.selectSpeed(s.board,true)==!ownedByDisplay);
        if(ownedByDisplay)assert(s.phy[0]==3 && !s.pulses);
        else assert(s.pulses && s.board.comboOwned && s.board.laneReady());
    }
    for(bool fromHost:{false,true})for(bool flip:{false,true})for(bool stuck:{false,true}){
        // UCSI may report the next consumer without a Detached sample.
        Sim s;RoleCore core{s.board,s.qmp,s.host};
        assert(s.board.deviceSession(false) && s.qmp.selectSpeed(s.board,true));
        assert(core.resetDevice());
        if(fromHost)assert(core.enter() && core.halt());
        else assert(core.startPeripheral() && s.board.deviceSession(false));
        s.disturbed=2;s.afterAddress=4;s.pin[1]=flip;
        if(fromHost)assert(core.leave());
        const unsigned resets=s.pulses;
        if(stuck)s.mode=Sim::HangNext;
        assert(s.qmp.selectSpeed(s.board,true) && s.pulses>resets && !s.disturbed);
        assert(s.board.ss==!stuck && s.board.laneReady());
        if(stuck)assert(s.qmp.error==Qmp::Timeout && !s.board.comboOwned);
        else assert(s.qmp.reverse==flip && !s.qmp.error);
        assert(core.resetDevice() && core.startPeripheral());
    }
    {   // Missing clock on the old lane must prevent any new PHY reset.
        Sim s;assert(s.board.deviceSession(false) && s.qmp.selectSpeed(s.board,true));
        const unsigned before=s.pulses;
        s.mode=Sim::Hung;
        assert(!s.qmp.selectSpeed(s.board,true) && s.pulses==before && s.board.comboOwned);
        assert(s.qmp.error==Qmp::Ownership && s.phy[Qmp::pwr]==1);
    }
    if(argc==3){
        for(unsigned side:{0u,1u}){
            Sim s;s.pin[1]=side;
            assert(s.board.deviceSession(false) && s.qmp.selectSpeed(s.board,true));
            assert(s.qmp.parkCombo(s.board,[&](unsigned off,unsigned value){
                s.phy[off/4]=value;printf("%u %u %u\n",side,off,value);
            }));
        }
        return 0;
    }
    if(argc==2){
        for(unsigned side:{0u,1u}){
            Sim s;
            assert(s.board.deviceSession(false));
            assert(s.qmp.program(s.board,side,[&](unsigned off,unsigned v){
                assert(!(off&3) && off<0x3000);
                s.phy[off/4]=v;
                printf("%u %u %u\n",side,off,v);
            }));
        }
        return 0;
    }
    for(bool high:{false,true}){
        Sim s;
        RoleCore core{s.board,s.qmp,s.host};
        for(unsigned i=0;i<4;i++){
            s.pin[1]=i&1;
            constexpr unsigned revisions[]={0u,0x3137302au,0x3230302au,~0u};
            s.d[0x1a0/4]=revisions[i];
            const unsigned ctl=0x801020|((i&1)<<10);
            s.link[9]=ctl;
            assert(s.qmp.selectSpeed(s.board,high) && s.board.ss==high);
            assert(core.resetDevice() && s.link[9]==(high?0x801020u:ctl));
            s.link[9]=ctl; // independent, pre-capped host handoff
            s.q[Qmp::select]|=2;
            s.d[0x60c/4]=0x02a00053u;
            s.link[4]=0x03bc1e62u;
            uint32_t ctrl=s.d[68],guctl=s.d[71],usb2=s.d[128],pipe=s.d[176],mux=s.q[0x810/4];
            assert(core.enter() && core.isHost() && !core.resetHost);
            assert(s.resetWrites==i); // no HCRST before AppleUSBXHCI
            assert(!(s.q[Qmp::select]&2));
            assert(s.hostWait==i+1 && s.roleWait==i*4+2);
            assert((s.d[71]&0x30500)==0x30500 && (s.d[71]&0xe00000)==
                   (i==1 || i==2 ? 0x200000u : guctl&0xe00000));
            assert(s.d[0x12c/4]==0x21891 && s.link[9]==(high?0x801020u:ctl));
            assert(s.d[0x60c/4]==(i==1 || i==2?0x02a10053u:0x02a00053u));
            assert(s.link[4]==(high && i==1?0x03061e05u:0x03bc1e62u));
            assert(!core.leave() && core.failure==13);
            core.failure=0;
            s.host[8]=1;s.host[9]=0;
            assert(!core.halted() && !core.leave());
            core.failure=0;
            assert(core.halt() && core.halted() && core.leave() && !core.isHost());
            assert(s.resetWrites==i+1); // after retirement, exactly once
            assert(s.q[Qmp::select]&2);
            assert(s.roleWait==i*4+4 && s.d[0x12c/4]==0x1891 && s.link[9]==ctl);
            assert(s.d[0x60c/4]==0x02a00053u && s.link[4]==0x03bc1e62u);
            assert(ctrl==s.d[68] && guctl==s.d[71] && usb2==s.d[128] && pipe==s.d[176] && mux==s.q[0x810/4]);
            assert(core.resetDevice() && (s.d[448]&7)==(high?5:0));
        }
    }
    for(bool high:{false,true})for(bool reverse:{false,true}){
        Sim s;RoleCore core{s.board,s.qmp,s.host};
        s.pin[1]=reverse;
        assert(s.board.deviceSession(false) && s.board.parked);
        assert(s.qmp.selectSpeed(s.board,high) && s.board.ss==high);
        assert((s.phy[0]&3)==(high?3u:1u) && s.board.comboOwned==high);
        assert((s.q[0x810/4]&0x10100000)==0x10000000 && !(s.q[Qmp::ssPresent]&(1u<<24)));
        s.traceSignals=true;s.d[71]|=1u<<8;
        assert(core.resetDevice() && core.startPeripheral() && s.deviceWait==1);
        assert(!(s.d[71]&256) && (s.q[Qmp::select]&2));
        assert(!s.board.parked && s.board.laneReady() && !core.startPeripheral());
        assert((s.q[0x810/4]&0x10100000)==0x10100000 &&
               bool(s.q[Qmp::ssPresent]&(1u<<24))==high);
        s.d[176]|=1u<<17;
        assert(s.board.deviceSession(false) && s.board.laneReady());
        assert(!(s.d[176]&(1u<<17)));
        assert(s.signalCount==(high?5u:3u));
        assert(!s.signal[0] && s.signal[1]==1 && !s.signal[s.signalCount-1]);
        if(high)assert(s.signal[2]==3 && s.signal[3]==2);
        s.traceSignals=false;
        assert(s.qmp.selectSpeed(s.board,false) && !s.board.ss);
        assert(!s.board.comboOwned && (s.phy[0]&3)==1 && s.board.laneReady());
        assert(s.board.phySuspended==high);
        if(high){
            assert(s.gcc[28]==0x80000000u && s.gcc[29]==2 && s.phy[Qmp::start]==~0u);
            assert(s.phy[1]==0 && s.phy[2]==1 && !s.phy[Qmp::pwr] && !(s.d[448]&7));
            assert(core.resetDevice() && core.startPeripheral() && !s.board.ss);
            assert(s.board.deviceSession(false) && s.qmp.selectSpeed(s.board,true));
            assert(!s.board.phySuspended && s.board.ss && s.board.laneReady());
        }
    }
    for(auto mode:{Sim::Normal,Sim::DelayedFlag,Sim::AutoGate}){
        Sim s;s.mode=mode;
        assert(s.board.deviceSession(false) && s.qmp.selectSpeed(s.board,true));
        assert(s.qmp.selectSpeed(s.board,false));
        assert(!(s.gcc[28]&1) && (s.gcc[29]&3)==2 && s.board.phySuspended);
        assert(s.gateWaits==unsigned(mode!=Sim::AutoGate) && s.board.laneReady());
        assert(s.qmp.selectSpeed(s.board,true) && s.board.ss && s.board.laneReady());
        assert(s.gateWaits==2u*unsigned(mode!=Sim::AutoGate));
    }
    {Sim s;s.mode=Sim::GateStuck;
     assert(s.board.deviceSession(false) && s.qmp.selectSpeed(s.board,true));
     assert(!s.qmp.selectSpeed(s.board,false) && s.qmp.error==Qmp::Timeout && s.qmp.detail==7);
     assert(!s.board.laneReady());}
    for(auto f:{Sim::StuckDevice,Sim::StuckHost,Sim::StuckHalt}){
        Sim s;RoleCore core{s.board,s.qmp,s.host};
        assert(s.qmp.selectSpeed(s.board,true));
        s.mode=f;
        if(f==Sim::StuckDevice){assert(!core.resetDevice() && core.failure==2);continue;}
        assert(core.resetDevice());
        if(f==Sim::StuckHost){
            assert(core.enter() && !s.resetWrites);
            assert(!core.halt() && core.failure==RoleCore::HostResetCommand && !core.resetHost);
            assert(!core.leave() && !core.halt() && s.resetWrites==1);
            continue;
        }
        s.mode=Sim::Normal;assert(core.enter());s.mode=f;s.host[8]=1;s.host[9]=0;
        assert(!core.halt() && core.failure==11 && !core.leave());
    }
    {Sim s;RoleCore core{s.board,s.qmp,s.host};s.host[4]=0;
     assert(core.resetDevice() && !core.enter() && core.failure==17 && core.halted() && core.halt() && core.leave());}
    for(bool ss:{false,true})for(unsigned f=0;f<12;++f){
        Sim s;RoleCore core{s.board,s.qmp,s.host};
        assert(s.qmp.selectSpeed(s.board,ss) && core.resetDevice());
        if(f<5){
            const unsigned word[]={6,7,12,13,14};
            s.host[8+word[f]]=f==4?1:64;
            assert(!core.enter() && core.failure==RoleCore::HostStartDirty && !s.resetWrites);
        }else if(f==5){
            s.host[8]=1;
            assert(!core.enter() && core.failure==RoleCore::HostStartBusy && s.host[8]==1);
        }else if(f==6){
            s.fatalHost=true;
            assert(!core.enter() && core.failure==RoleCore::HostStartError && !s.resetWrites);
        }else{
            s.host[8+6]=1; // CRCR.RCS is not a ring base
            s.notReady=8;
            assert(core.enter() && !s.resetWrites && !s.notReady);
            if(f==7){
                s.resetWait=200;s.host[8]=2;Sim::step();
                assert(core.halt() && s.resetWrites==1 && core.resetHost && !s.resetWait);
            }else if(f==8){
                s.notReady=501;Sim::step();
                assert(!core.halt() && core.failure==RoleCore::HostResetReady && !s.resetWrites);
            }else if(f==9){
                s.resetWait=499;
                assert(core.halt() && core.resetHost && !s.resetWait && s.resetWrites==1);
            }else if(f==10){
                s.fatalHost=true;
                assert(!core.halt() && core.failure==RoleCore::HostResetError && !core.leave());
            }else{
                s.notReady=2;Sim::step();
                assert(core.halt() && core.resetHost && s.resetWrites==1);
            }
        }
        if(f<7){
            const unsigned cmd=s.host[8],reason=core.failure;
            assert(!core.hostAdmitted && !core.halt() && !core.suspendSchedule());
            assert(!core.leave() && !s.resetWrites && s.host[8]==cmd && core.failure==reason);
        }
    }
    for(bool ss:{false,true})for(bool duringReset:{false,true}){
        Sim s;RoleCore core{s.board,s.qmp,s.host};
        assert(s.qmp.selectSpeed(s.board,ss) && core.resetDevice() && core.enter());
        if(duringReset)s.resetWait=30;
        else{s.notReady=30;Sim::step();}
        s.loseRole=3;
        assert(!core.halt() && core.failure==RoleCore::HostResetOwner);
        assert(!core.halt() && !core.suspendSchedule() && !core.leave());
        assert(s.resetWrites==unsigned(duringReset) && !core.resetHost);
        assert((duringReset?s.resetWait:s.notReady)==27);
    }
    for(unsigned fail:{0u,1u,2u}){
        Sim s;RoleCore core{s.board,s.qmp,s.host};
        assert(s.qmp.selectSpeed(s.board,true) && core.resetDevice() && core.enter());
        s.resetWait=28;s.pipeGap=fail==1?26:6;
        if(fail==2)s.loseRole=5;
        assert(core.halt()==!fail && s.resetWrites==1);
        if(fail){
            assert(core.failure==RoleCore::HostResetOwner && !core.resetHost && !core.leave());
            assert(!(core.diagIso&128) && !core.diagCmd && !core.diagSts);
        }else assert(core.resetHost && !s.resetWait && core.leave());
    }
    // Blank GSNPSID is tolerated only during HCRST. No in-flight
    // command is replayed, even when the register is absent for good.
    for(bool ss:{false,true})for(unsigned idle:{0u,~0u})for(unsigned fault=0;fault<7;fault++){
        Sim s;RoleCore core{s.board,s.qmp,s.host};
        assert(s.qmp.selectSpeed(s.board,ss) && core.resetDevice() && core.enter());
        s.resetWait=33;
        s.idValue=idle;s.idGap=12;
        if(fault==1)s.idGap=550;
        if(fault==2)s.idValue=0x55330001;
        if(fault==3)s.clocksLost=5;
        if(fault==4)s.loseRole=3;
        if(fault==5)s.idGap=500;
        if(fault==6){s.idGap=0;s.notReady=8;Sim::step();}
        const bool success=!fault || fault>=5;
        assert(core.halt(true)==success && s.resetWrites==1);
        if(success){
            assert(core.blankReads==(fault==5?499u:fault?0u:11u));
            assert(!s.resetWait && core.resetHost && core.leave());
        }else{
            assert(core.failure==RoleCore::HostResetOwner && core.resetStep==3);
            assert(!core.diagCmd && !core.diagSts && !core.resetHost);
            if(fault==2)assert(s.resetWait==32 && !core.blankReads);
            if(fault==3)assert(s.resetWait==28);
        }
    }
    puts("HES host reset: transient, permanent, wrong IP, lost clock, changed role, deadline and CNR OK");
    for(bool ss:{false,true})for(unsigned n=0;n<16;n++){
        Sim s;RoleCore core{s.board,s.qmp,s.host};
        assert(s.qmp.selectSpeed(s.board,ss) && core.resetDevice() && core.enter());
        s.host[6]=0x800;
        switch(n){
            case 0:break; // family already reset and all users retired
            case 1:break; // same hardware but no retirement proof
            case 2:s.host[8+6]=64;break;
            case 3:s.host[8+12]=128;break;
            case 4:s.host[8+14]=2;break;
            case 5:s.host[6]=0x7fe0;break;
            case 6:s.host[6]=~0u;break;
            case 7:s.host[8]=4;break;
            case 8:s.host[8+7]=1;break;
            case 9:s.host[8+13]=1;break;
            default:s.host[0x800/4+24+(n==10?0:n==11?2:n-8)]=16;
                if(n==10)s.host[0x800/4+24]=2;
        }
        assert(core.halt(n!=1) && core.resetHost);
        assert(s.resetWrites==unsigned(n!=0) && core.retiredClean==(n==0));
        assert(core.leave());
    }
    puts("HES xHCI: reset-equivalent retirement, live ring rejection and bounded PIPE recovery OK");
    for(unsigned pass:{1u,2u})for(unsigned next:{1u,2u,4u}){
        Sim s;RoleCore core{s.board,s.qmp,s.host};
        assert(s.qmp.selectSpeed(s.board,true) && core.resetDevice() && core.enter());
        s.host[6]=0x800;s.lateCmd=next;s.intervene=pass;
        if(next==2)s.resetWait=5;
        assert(core.halt(true)==(next==2));
        assert(!core.retiredClean && s.resetWrites==unsigned(next==2));
        if(next==2)assert(!s.resetWait && core.leave());
        else assert(s.host[8]==next && !core.resetHost);
    }
    puts("HES xHCI: clean idle admission, rejected foreign rings, owner loss, in-progress reset and 500 ms deadline OK");
    for(unsigned side:{0u,1u}){
        Sim s;
        s.pin[1]=side;
        assert(s.qmp.selectSpeed(s.board,true));
        assert(s.pulses && s.board.ss && s.programmed && s.phy[4]==side+2);
        assert(!s.qmp.error && s.board.laneReady() && s.board.idle());
        for(auto &v:hes_usb_qmp_table)assert(s.phy[v[0]/4]==v[1]);
        unsigned pulse=s.pulses;
        assert(s.qmp.selectSpeed(s.board,true) && pulse==s.pulses);
        s.pin[1]^=1;
        assert(s.qmp.selectSpeed(s.board,true) && pulse<s.pulses && s.phy[4]==3-side);
        assert(s.qmp.selectSpeed(s.board,false) && !s.board.ss && s.board.laneReady());
        assert(s.qmp.selectSpeed(s.board,true));
        s.mode=Sim::BadRestore;
        assert(!s.qmp.selectSpeed(s.board,false));
    }
    for(unsigned side:{0u,1u}){
        Sim s;s.mode=Sim::MaskLane;s.pin[1]=side;
        assert(s.board.deviceSession(false) && s.qmp.selectSpeed(s.board,true));
        assert(s.board.ss && s.board.comboOwned && !s.qmp.error && s.programmed);
        assert(!s.phy[(side?0x143c:0x183c)/4] && s.phy[(side?0x183c:0x143c)/4]==0x1f);
        const auto &last=hes_usb_qmp_table[165];
        assert(s.phy[last[0]/4]==last[1] && s.board.laneReady());
        assert(s.qmp.selectSpeed(s.board,false) && !s.board.comboOwned);
    }
    for(auto f:{Sim::Hung,Sim::MaskHung,Sim::BadStart,Sim::Flip,Sim::StuckMux}){
        Sim s;s.mode=f;
        assert(s.qmp.selectSpeed(s.board,true));
        assert(s.qmp.error && !s.board.ss && s.board.laneReady() && s.board.idle());
        if(f==Sim::MaskHung)assert(s.qmp.error==Qmp::Timeout && s.programmed);
        if(f==Sim::BadStart)assert(s.qmp.error==Qmp::Readback && !s.programmed);
        assert(s.gcc[29]==2 && !s.board.comboOwned && (s.phy[0]&3)==1);
    }
    {Sim s;s.mode=Sim::Drop;assert(!s.qmp.selectSpeed(s.board,true));}
    {Sim s;s.pin[0]=0x200;assert(s.qmp.selectSpeed(s.board,true) && !s.pulses && !s.board.ss);}
    {Sim s;s.phy[0]=3;assert(!s.qmp.selectSpeed(s.board,true) && !s.pulses);
     assert(!s.qmp.stop(s.board) && s.phy[0]==3 && !s.board.comboOwned);}
    {Sim s;assert(s.qmp.selectSpeed(s.board,true));s.phy[0]=2;
     assert(!s.board.laneReady() && !s.qmp.stop(s.board) && s.phy[0]==2);}
    {Sim s;s.d[449]=1u<<31;assert(!s.qmp.selectSpeed(s.board,true) && !s.pulses);}
    puts("HES .117 USB3 166 pairs, CC1/CC2, HS/SS role replug, reset/clock timeout and rollback OK");
}
#endif
