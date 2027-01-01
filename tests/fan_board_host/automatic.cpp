// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "common.h"
#include <chrono>
#include <cstdlib>
#include "HesPowerBoard.cpp"
namespace {
std::atomic<uint64_t> hostUs{1000000};
thread_local bool hostGuard=false;
std::vector<std::thread> hostThreads;
void (*hostWorker)(void *,wait_result_t);
unsigned hostThreadCalls=0,hostMode=0,hostLoops=0,stage=0;
unsigned writes=0,enables=0,powerStops=0,stopReadFailures=0;
int thermalMc=55000,modelRpm=6500;
bool dark=false,failRt=false;
uint8_t regs[4][256]{};
uint32_t thermalWords[0x8000/4]{};
struct EndWorker{};
void setThermal(bool valid=true) {
    for(unsigned b=0;b<HES_TSENS_BANK_COUNT;b++)
        for(unsigned s=0;s<hes_tsens_banks[b].sensors;s++) {
            uint32_t addr;assert(hes_tsens_status_address(b,s,&addr));
            thermalWords[(addr-(hes_tsens_banks[0].tm_base&~0x3fffU))/4]=
                valid?HES_TSENS_VALID|unsigned(thermalMc/100):0;
        }
}
bool isOff() {return regs[3][0x44]==0 && regs[1][0x44]==2 &&
    !(regs[0][0x46]&0x80) && regs[0][0x43]==0;}
int blockFor(uint32_t bus,uint32_t ppid) {
    for(unsigned i=0;i<4;i++) {uint32_t b,p;
        assert(hes_fan_hw_endpoint(hes_fan_hw_block(i),&b,&p));
        if(b==bus && p==ppid)return int(i);
    }
    assert(false);return -1;
}
void prepareNext() {
    if(hostMode==0) {
        if(stage==0 && fanAutomatic.on && fanAutomatic.trim>=2) {
            thermalMc=65000;modelRpm=9800;stage++;
        }else if(stage==1 && fanAutomatic.target==9800) {
            thermalMc=75000;modelRpm=12400;stage++;
        }else if(stage==2 && fanAutomatic.target==12400) {dark=true;stage++;
        }else if(stage==3 && fanAutomatic.stops==1) {
            assert(fanAutomatic.stopped==HesFanAutomatic::Dark && fanAutomatic.verifiedOff==15);
            dark=false;thermalMc=65000;modelRpm=9800;stage++;
        }else if(stage==4 && fanAutomatic.starts==2) {thermalMc=40000;modelRpm=7000;stage++;
        }else if(stage==5 && fanAutomatic.stops==2) {
            assert(fanAutomatic.stopped==HesFanAutomatic::Cooled && fanAutomatic.verifiedOff==15);
            stage++;throw EndWorker{};
        }
    }else if(hostMode==1 || hostMode==2 || (hostMode>=7 && hostMode<=10)) {
        if(hostLoops>20)throw EndWorker{};
    }else if(fanAutomatic.on && stage==0) {
        stage++;
        if(hostMode==3)setThermal(false);
        if(hostMode==4 || hostMode==5) {dark=true;stopReadFailures=hostMode==4?1:100;}
        if(hostMode==6) {
            hostUs.fetch_add(4000000);
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
        }
        if(hostMode==11) {
            // Main shutdown stalls after disarming but before any transfer.
            fanAutomaticDisarm(nullptr,false);hostUs.fetch_add(250000);
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
        }
        if(hostMode==12)failRt=true;
    }else if(stage && fanAutomatic.fault!=HesFanAutomatic::Good) {
        if(hostLoops>35)throw EndWorker{};
    }
    if(hostMode!=3 || !stage)setThermal();
}
}
uint64_t mach_absolute_time(){return hostUs.load()*1000;}
void IODelay(unsigned us){hostUs.fetch_add(us);}
void IOSleep(unsigned ms) {
    if(hostGuard){std::this_thread::sleep_for(std::chrono::milliseconds(1));return;}
    hostUs.fetch_add(uint64_t(ms)*1000);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    if(!fanAutomaticReady)return;
    ++hostLoops;assert(hostLoops<200);prepareNext();
}
bool PE_parse_boot_argn(const char *arg,void *out,int bytes) {
    assert(bytes==4);uint32_t value;
    if(!strcmp(arg,"hes-power"))value=1;
    else if(!strcmp(arg,"hes-fan"))value=hostMode==10?5:4;
    else return false;
    *static_cast<uint32_t *>(out)=value;return true;
}
int kernel_thread_start(void (*fn)(void *,wait_result_t),void *p,thread_t *out) {
    *out=reinterpret_cast<void *>(1);
    if(!hostThreadCalls++){hostWorker=fn;return 0;}
    if(hostMode==1)return 5;
    if(hostMode!=2)hostThreads.emplace_back([=]{hostGuard=true;fn(p,0);});
    return 0;
}
IODeviceMemory *IODeviceMemory::withRange(uint64_t pa,uint64_t) {
    // This host has no mapping API. Only the Board's synthetic TSENS RAM exists.
    assert(pa==(hes_tsens_banks[0].tm_base&~0x3fffULL));
    static IODeviceMemory memory;return &memory;
}
IOMemoryMap *IODeviceMemory::map(IOOptionBits options) {
    assert(options&kIOMapReadOnly);
    static IOMemoryMap map{sizeof(thermalWords),reinterpret_cast<uintptr_t>(thermalWords)};
    return &map;
}
extern "C" bool hes_display_first_flip_seen(){return true;}
extern "C" bool hes_panel_dark_get(){return dark;}
extern "C" void hes_sleep_board_start(){}
void hes_battery_publish(const hes_battery &,const hes_usb_input *){assert(false);}
void hes_battery_invalidate(const hes_usb_input *){assert(false);}
extern "C" int hes_spmi_channel_info(uint32_t bus,uint32_t ppid,uint32_t *apid,uint32_t *owner) {
    (void)blockFor(bus,ppid);if(apid)*apid=1;if(owner)*owner=hostMode==9?1:0;return 0;
}
extern "C" int baldur_spmi_read8(uint32_t bus,uint32_t ppid,uint8_t reg,uint8_t *out) {
    const int b=blockFor(bus,ppid);
    if(b==2 && reg==0x10) {
        if(failRt)return -1;
        const bool running=regs[3][0x44]==0x80 || hostMode==7;
        *out=running?uint8_t((hostUs.load()/(30000000/unsigned(modelRpm)/2))&1):0;return 0;
    }
    if(b==3 && reg==0x44 && fanAutomaticGate.stopping && stopReadFailures) {
        --stopReadFailures;return -1;
    }
    *out=regs[b][reg];return 0;
}
extern "C" int baldur_spmi_write8(uint32_t bus,uint32_t ppid,uint8_t reg,uint8_t value) {
    const int b=blockFor(bus,ppid);++writes;
    if(b==3 && reg==0x44) {
        if(value==0x80) {
            assert(regs[1][0x44]==0x82 && regs[0][0x46]==0x80);++enables;
        }else ++powerStops;
    }
    regs[b][reg]=b==0 && reg==0x46?uint8_t(value&0xdb):b==0 && reg==0x47?0:value;
    return 0;
}
extern "C" int baldur_spmi_write16le(uint32_t bus,uint32_t ppid,uint8_t reg,uint16_t value) {
    assert(blockFor(bus,ppid)==0 && reg==0x44 && value<=63);++writes;
    regs[0][reg]=uint8_t(value);regs[0][reg+1]=uint8_t(value>>8);return 0;
}
int main(int argc,char **argv) {
    setvbuf(stdout,nullptr,_IONBF,0);
    assert(argc==2);hostMode=unsigned(atoi(argv[1]));
    const uint8_t types[]={0x13,0x10,0x10,0x10},subs[]={11,0x13,0x15,0x12};
    for(unsigned i=0;i<4;i++){regs[i][4]=types[i];regs[i][5]=subs[i];}
    const uint8_t power[]={2,0,4,0,0,1,0x80};memcpy(regs[3]+0x40,power,7);
    regs[1][0x44]=2;regs[1][0x46]=regs[2][0x46]=0x80;regs[2][0x44]=1;
    if(hostMode==8)regs[0][0x46]=0x80;
    setThermal();baldur_platform_ipc_start();
    assert(hostWorker);assert(fanLevel==(hostMode==10?0U:4U));
    if(hostMode==1 || hostMode==2 || hostMode==9 || hostMode==10) {
        initFanHardware();if(fanLevel==4)initFanAutomatic();sweep(false);
        HesFanAutomaticPort port(fanAutomaticIo,fanAutomaticHooks);
        tickFanAutomatic(port,nowMs());
    }else try {hostWorker(nullptr,0);} catch(const EndWorker &){}
    __atomic_store_n(&fanAutomaticWatchdogDone,1U,__ATOMIC_RELEASE);
    for(auto &t:hostThreads)t.join();
    if(hostMode==0) {assert(stage==6 && enables==2 && isOff() && !fanAutomaticGate.closed);}
    else if(hostMode==1 || hostMode==2 || (hostMode>=7 && hostMode<=10)) {
        assert(!writes && !fanAutomaticGate.used);
        if(hostMode==1 || hostMode==2)assert(!fanAutomaticReady);
    }else {
        assert(enables==1 && isOff() && fanAutomaticGate.closed);
        if(hostMode==3)assert(fanAutomatic.fault==HesFanAutomatic::Temperature);
        if(hostMode==4 || hostMode==5) {
            assert(fanAutomatic.fault==HesFanAutomatic::Shutdown);
            assert(fanAutomaticGate.backupTaken && powerStops==2);
        }
        if(hostMode==6)assert(fanAutomaticGate.backupTaken);
        if(hostMode==11)assert(fanAutomaticGate.backupTaken);
        if(hostMode==12)assert(fanAutomatic.fault==HesFanAutomatic::Feedback);
    }
    if(fanAutomaticLock){IOLockFree(fanAutomaticLock);fanAutomaticLock=nullptr;}
    printf("REAL BOARD AUTOMATIC PASS mode=%u writes=%u enables=%u shutdowns=%u\n",
        hostMode,writes,enables,powerStops);
}
