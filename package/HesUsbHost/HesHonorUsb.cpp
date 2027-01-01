// SPDX-License-Identifier: BSD-2-Clause-Patent
#define HES_USB_DUAL_ROLE 1
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include "Honor/HesRoleCore.h"
#include "HesHonorUsbTuning.h"
extern "C" {
int hes_honor_usb_read_tuning(void *,unsigned);
unsigned short hes_usb_qmp_table[166][2]{};
}
namespace {
struct Mapping {
    IOMemoryMap *mapping=nullptr;
    heshonor::Page<true> page;
    bool open(uint64_t pa,unsigned bytes,bool write=true){
        const uint64_t skew=pa&0x3fffu,span=(skew+bytes+0x3fffu)&~0x3fffull;
        IODeviceMemory *memory=IODeviceMemory::withRange(pa-skew,span);
        IOOptionBits flags=kIOMapAnywhere|kIOMapInhibitCache;
        if(!write)flags|=kIOMapReadOnly;
        mapping=memory?memory->map(flags):nullptr;
        OSSafeReleaseNULL(memory);
        if(!mapping || !mapping->getVirtualAddress() || mapping->getLength()<span)return false;
        page=heshonor::Page<true>(reinterpret_cast<volatile uint32_t *>(mapping->getVirtualAddress()+skew),bytes/4);
        return true;
    }
    ~Mapping(){OSSafeReleaseNULL(mapping);}
};
void sync(){__asm__ volatile("dsb sy":::"memory");}
void wait(unsigned us){if(us>=1000)IOSleep((us+999)/1000);else IODelay(us);}
}
// One opt-in boot handoff only. AppleUSBXHCI remains the owner after this
// returns. No PHY reset or role change is attempted behind that driver.
extern "C" int hes_honor_usb_enter_host()
{
    uint8_t raw[HES_HONOR_QMP_BYTES]{};
    int error=-1;
    for(unsigned i=0;i<120;++i){
        error=hes_honor_usb_read_tuning(raw,sizeof(raw));
        if(!error)break;
        IOSleep(250);
    }
    if(error || !hes_honor_qmp_decode(raw,sizeof(raw),hes_usb_qmp_table)){
        printf("HES USB3: local QMP tuning unavailable/invalid; no PHY writes\n");return -1;
    }
    Mapping core,q,link,ref,m31,eud,gcc,domain,phy,pin,host;
    if(!core.open(0xa60c000,0x1000) || !q.open(0xa6f8000,0x1000) ||
       !link.open(0xa60d000,0x1000) || !ref.open(0x1fd5000,0x1000,false) ||
       !m31.open(0x88e3000,0x1000,false) || !eud.open(0x88e2000,4,false) ||
       !gcc.open(0x139000,0x1000) || !domain.open(0x150000,0x1000) ||
       !phy.open(0x88e8000,0x3000) || !pin.open(0xf13c000,8,false) ||
       !host.open(0xa600000,0x8000))return -1;
    hesusb::Stock243 board{core.page,q.page,link.page,ref.page,m31.page,eud.page,
        {gcc.page,domain.page,q.page,phy.page+1024,phy.page},false,sync,wait};
    hesusb::Qmp qmp{phy.page,domain.page,gcc.page,pin.page};
    if(!qmp.selectSpeed(board,true)){
        printf("HES USB3: PHY refused/fault=%u detail=%u handoff=%u\n",qmp.error,qmp.detail,board.fault);
        return -1;
    }
    hesusb::RoleCore role{board,qmp,host.page};
    if(!role.enter()){
        printf("HES USB3: host handoff failed=%u; stop adoption\n",role.failure);
        return -1;
    }
    printf("HES USB3: reference host handoff ss=%u reverse=%u phy_fallback=%u\n",
           unsigned(board.ss),unsigned(qmp.reverse),qmp.error);
    return board.ss?2:1;
}
