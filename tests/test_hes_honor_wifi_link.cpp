// SPDX-License-Identifier: BSD-2-Clause-Patent
// Actual sequencer with PCI config, RCG and link timing substituted.
#include "HesHonorWifiLink.h"
#include "HesWcn7850Hw.h"
#include <cassert>
#include <cstdio>
#include <map>
#include <vector>
constexpr uint64_t gcc=HES_WCN_GCC_BASE, phy=HES_WCN_PHY_BASE, parf=HES_WCN_PARF_BASE;
constexpr uint64_t dbi=HES_WCN_DM_CORE_BASE, cfg=dbi+0x100000;
constexpr uint64_t bar=HES_WCN_OBSERVED_EP_BASE, atu=HES_WCN_IATU_BASE;
constexpr uint64_t wlan=HES_WCN_TLMM_BASE+16*0x1000, perst=HES_WCN_TLMM_BASE+102*0x1000;
constexpr uint8_t qmp[]={0x40,0x14,3,0,0x08,0x04,7,2};
struct Event { uint64_t pa; uint32_t value; bool write; };
struct Mock {
    std::map<uint64_t,uint32_t> regs;
    std::vector<Event> events;
    unsigned ops=0,fail=0,failSupply=0,supplies=0;
    unsigned timeout=0,timeoutClock=0,readsSinceStart=0;
    bool afterWriteFailure=false,corrupt=false,badId=false;
    uint64_t delayed=0;
    Mock() {
        regs[cfg]=0x110717cb; regs[cfg+8]=0x02800001;
        regs[cfg+0x10]=4; regs[cfg+4]=0xf9000007;
        regs[dbi+4]=0xf9000007; regs[bar+0x224]=0x200;
        regs[gcc+0x6b004]=1; regs[gcc+0x6c000]=1;
    }
    static bool read(void *ctx,uint64_t pa,uint32_t *out) {
        auto &s=*static_cast<Mock *>(ctx);
        ++s.ops;
        if(s.ops==s.fail)return false;
        uint32_t v=s.regs[pa];
        if(pa==cfg && s.badId)v=0x110e17cb;
        if(pa==gcc+0x6b078 && s.timeout!=2)v&=~1u;
        const unsigned clockOffs[]={0x6b040,0x6b044,0x6b054,0x6b074};
        if(s.timeoutClock && pa==gcc+clockOffs[s.timeoutClock-1])v|=1u<<31;
        if((pa==gcc+0x6b004 || pa==gcc+0x6c000) && s.timeout!=1 &&
           !(s.timeout==5 && pa==gcc+0x6c000) && !(v&1))v|=1u<<31;
        if(pa==phy+0x1414 && s.timeout==3)v=0x80;
        if(pa==dbi+0x728 && (s.regs[parf+0x1b0]&0x100) && s.timeout!=4)v=0x11;
        if(pa==dbi+0x72c && (s.regs[parf+0x1b0]&0x100) && s.timeout!=4)v=0x10;
        if(pa==cfg+0x10 && v==UINT32_MAX)v=0xffe00004;
        if(s.corrupt && !s.events.empty() && s.events.back().write && s.events.back().pa==pa)
            v^=0xffffffff;
        s.events.push_back({pa,v,false}); *out=v; return true;
    }
    static bool write(void *ctx,uint64_t pa,uint32_t value) {
        auto &s=*static_cast<Mock *>(ctx); ++s.ops;
        if(s.ops==s.fail && !s.afterWriteFailure)return false;
        // No SMMU/global, BT, SID LUT, DMA/MSI or arbitrary GPIO access.
        assert(pa<0x15000000 || pa>=0x15100000);
        assert(pa!=dbi+0x820 && pa!=dbi+0x828);
        assert(pa<parf+0x2000 || pa>=parf+0x3000);
        if(pa==cfg+4 || pa==dbi+4) {
            assert(!(value&0xffff0000)); assert(!(value&4));
        }
        if(pa==cfg+0x10)assert(!(s.regs[cfg+4]&7));
        if(pa==perst && (value&0x200))assert(s.regs[perst+4]==0);
        if(pa==wlan && (value&0x200))assert(s.regs[wlan+4]==0);
        if(pa==phy+0x1400)assert(!(s.regs[gcc+0x6c028]&1));
        if(pa==phy+0x1444)assert(!(s.regs[gcc+0x6b090]&3));
        s.regs[pa]=value; s.events.push_back({pa,value,true});
        return s.ops!=s.fail;
    }
    static void delay(void *ctx,unsigned us) {
        assert(us>0 && us<=100000); static_cast<Mock *>(ctx)->delayed+=us;
    }
    static int supply(void *ctx,unsigned which) {
        auto &s=*static_cast<Mock *>(ctx); assert(which==s.supplies);
        assert(s.events.empty()); ++s.supplies;
        return s.failSupply==s.supplies?-1:0;
    }
    bool run(hes_honor_wifi_link_result &r,const uint8_t *p=qmp,size_t n=sizeof(qmp)) {
        const hes_honor_wifi_link_io io{this,read,write,delay,supply};
        return hes_honor_wifi_link_run(&io,p,n,&r);
    }
    bool hold(hes_honor_wifi_link_result &r,const uint8_t *p=qmp,size_t n=sizeof(qmp)) {
        const hes_honor_wifi_link_io io{this,read,write,delay,supply};
        return hes_honor_wifi_hold_reset_low(&io,p,n,&r);
    }
    bool releaseWlan(hes_honor_wifi_link_result &r,const uint8_t *p=qmp,size_t n=sizeof(qmp)) {
        const hes_honor_wifi_link_io io{this,read,write,delay,supply};
        return hes_honor_wifi_hold_wlan_released(&io,p,n,&r);
    }
    bool clocksReady(hes_honor_wifi_link_result &r,const uint8_t *p=qmp,size_t n=sizeof(qmp)) {
        const hes_honor_wifi_link_io io{this,read,write,delay,supply};
        return hes_honor_wifi_hold_clocks_ready(&io,p,n,&r);
    }
};
int main() {
    hes_honor_wifi_link_result r{};
    Mock good; assert(good.run(r));
    assert(r.phase==HES_WIFI_LINK_READY && r.endpoint==0x110717cb && r.selector==2);
    assert(r.bar_bytes==0x200000 && r.wrote && good.supplies==2);
    assert(good.regs[dbi+0x20]==0x40504040 && !(good.regs[cfg+4]&4));
    assert(good.delayed>=165000 && good.delayed<1000000);
    const unsigned count=good.ops;
    Mock held; assert(held.hold(r));
    assert(r.phase==HES_WIFI_LINK_RESET && r.wrote && !r.endpoint && !r.selector && !r.bar_bytes);
    assert(held.supplies==2 && held.delayed==10000);
    assert(held.regs[wlan+4]==0 && held.regs[perst+4]==0);
    for(const auto &e:held.events) {
        assert(e.pa>=HES_WCN_TLMM_BASE && e.pa<HES_WCN_TLMM_BASE+0x100000);
        if(e.write && (e.pa==wlan+4 || e.pa==perst+4))assert(e.value==0);
    }
    const unsigned prefixCount=held.ops;
    assert(prefixCount==18);
    for(unsigned fail=1;fail<=prefixCount;++fail)for(bool after:{false,true}) {
        Mock m;m.fail=fail;m.afterWriteFailure=after;
        assert(!m.hold(r) && m.ops==fail && r.phase==HES_WIFI_LINK_RESET);
        for(const auto &e:m.events)
            if(e.write && (e.pa==wlan+4 || e.pa==perst+4))assert(e.value==0);
    }
    for(unsigned which=1;which<=2;++which) {
        Mock m;m.failSupply=which;assert(!m.hold(r) && m.ops==0 && r.wrote);
    }
    Mock released; assert(released.releaseWlan(r));
    assert(r.phase==HES_WIFI_LINK_RESET && r.wrote && !r.endpoint && !r.selector && !r.bar_bytes);
    assert(released.supplies==2 && released.delayed==60000 && released.ops==20);
    assert(released.regs[wlan+4]==2 && released.regs[perst+4]==0);
    assert(released.events.size()==held.events.size()+2);
    for(size_t i=0;i<held.events.size();++i) {
        const auto &a=held.events[i], &b=released.events[i];
        assert(a.pa==b.pa && a.value==b.value && a.write==b.write);
    }
    for(const auto &e:released.events) {
        assert(e.pa>=HES_WCN_TLMM_BASE && e.pa<HES_WCN_TLMM_BASE+0x100000);
        if(e.write && e.pa==perst+4)assert(e.value==0);
    }
    assert(released.events[prefixCount].write && released.events[prefixCount].pa==wlan+4 &&
           released.events[prefixCount].value==2);
    assert(!released.events.back().write && released.events.back().pa==wlan+4 &&
           released.events.back().value==2);
    for(unsigned fail=1;fail<=released.ops;++fail)for(bool after:{false,true}) {
        Mock m;m.fail=fail;m.afterWriteFailure=after;
        assert(!m.releaseWlan(r) && m.ops==fail && r.phase==HES_WIFI_LINK_RESET);
        for(const auto &e:m.events) {
            assert(e.pa>=HES_WCN_TLMM_BASE && e.pa<HES_WCN_TLMM_BASE+0x100000);
            if(e.write && e.pa==perst+4)assert(e.value==0);
        }
    }
    for(unsigned which=1;which<=2;++which) {
        Mock m;m.failSupply=which;assert(!m.releaseWlan(r) && m.ops==0 && r.wrote);
    }
    Mock clocked; assert(clocked.clocksReady(r));
    assert(r.phase==HES_WIFI_LINK_CLOCKS && r.wrote && !r.endpoint && !r.selector && !r.bar_bytes);
    assert(clocked.supplies==2 && clocked.delayed==61000 && clocked.ops==44);
    assert(clocked.regs[wlan+4]==2 && clocked.regs[perst+4]==0);
    const auto checkClockPrefix=[](const Mock &m) {
        for(const auto &e:m.events) {
            const bool tlmm=e.pa>=HES_WCN_TLMM_BASE && e.pa<HES_WCN_TLMM_BASE+0x100000;
            const bool clock=e.pa==gcc+0x6b004 || e.pa==gcc+0x6c000 || e.pa==0x01fd5044 ||
                e.pa==gcc+0x52008 || e.pa==gcc+0x52000 || e.pa==gcc+0x52018 ||
                e.pa==gcc+0x6b040 || e.pa==gcc+0x6b044 || e.pa==gcc+0x6b054 || e.pa==gcc+0x6b074;
            assert(tlmm || clock);
            if(e.write && e.pa==perst+4)assert(e.value==0);
        }
    };
    checkClockPrefix(clocked);
    // Both new checkpoints remain byte-for-byte prefixes of the full run.
    for(const auto *m:{&released,&clocked})for(size_t i=0;i<m->events.size();++i) {
        const auto &a=m->events[i], &b=good.events[i];
        assert(a.pa==b.pa && a.value==b.value && a.write==b.write);
    }
    for(unsigned fail=1;fail<=clocked.ops;++fail)for(bool after:{false,true}) {
        Mock m;m.fail=fail;m.afterWriteFailure=after;
        assert(!m.clocksReady(r) && m.ops==fail);
        assert(r.phase==(fail<=20?HES_WIFI_LINK_RESET:HES_WIFI_LINK_CLOCKS));
        checkClockPrefix(m);
    }
    for(unsigned which=1;which<=2;++which) {
        Mock m;m.failSupply=which;assert(!m.clocksReady(r) && m.ops==0 && r.wrote);
    }
    for(unsigned domainTimeout:{1u,5u}) {
      Mock m;m.timeout=domainTimeout;assert(!m.clocksReady(r) && r.phase==HES_WIFI_LINK_CLOCKS);
      assert(m.ops<1100 && m.delayed<200000);checkClockPrefix(m); }
    for(unsigned clock=1;clock<=4;++clock) {
        Mock m;m.timeoutClock=clock;assert(!m.clocksReady(r) && r.phase==HES_WIFI_LINK_CLOCKS);
        assert(m.ops<300 && m.delayed<100000);checkClockPrefix(m);
    }
    for(unsigned fail=1;fail<=count;++fail)for(bool after:{false,true}) {
        Mock m; m.fail=fail; m.afterWriteFailure=after;
        assert(!m.run(r) && m.ops==fail && r.phase!=HES_WIFI_LINK_READY);
    }
    for(unsigned which=1;which<=2;++which) {
        Mock m; m.failSupply=which; assert(!m.run(r));
        assert(m.ops==0 && r.wrote && r.phase==HES_WIFI_LINK_SUPPLIES);
    }
    for(unsigned timeout=1;timeout<=4;++timeout) {
        Mock m; m.timeout=timeout; assert(!m.run(r));
        assert(m.ops<2000 && m.delayed<1000000);
        assert(r.phase== (timeout==1?HES_WIFI_LINK_CLOCKS:timeout==4?HES_WIFI_LINK_TRAIN:HES_WIFI_LINK_PHY));
    }
    { Mock m; m.badId=true; assert(!m.run(r));
      assert(r.phase==HES_WIFI_LINK_CONFIG && m.regs[cfg+0x10]==4); }
    { Mock m; m.regs[bar+0x224]=UINT32_MAX; assert(!m.run(r));
      assert(r.phase==HES_WIFI_LINK_BAR); }
    { Mock m; m.regs[bar+0x224]=0; assert(m.run(r) && r.selector==0); }
    { Mock m; m.corrupt=true; assert(!m.run(r) && m.ops<10); }
    for(size_t n=0;n<sizeof(qmp);++n)if(n%4 || !n) {
        Mock m; r.phase=77; assert(!m.run(r,qmp,n)); assert(!m.supplies && !m.ops && r.phase==77);
        Mock w; assert(!w.releaseWlan(r,qmp,n) && !w.supplies && !w.ops && r.phase==77);
        Mock c; assert(!c.clocksReady(r,qmp,n) && !c.supplies && !c.ops && r.phase==77);
    }
    const uint8_t bad[][4]={{0,0x20,1,0},{1,0,1,0},{0,0x14,0,0},{0x44,0x14,3,0}};
    for(auto &p:bad){Mock m;assert(!m.run(r,p,sizeof(p)) && !m.supplies);}
    for(auto &p:bad){Mock m;assert(!m.hold(r,p,sizeof(p)) && !m.supplies);}
    for(auto &p:bad){Mock m;assert(!m.releaseWlan(r,p,sizeof(p)) && !m.supplies && !m.ops);}
    for(auto &p:bad){Mock m;assert(!m.clocksReady(r,p,sizeof(p)) && !m.supplies && !m.ops);}
    { Mock m;m.corrupt=true;assert(!m.clocksReady(r) && m.ops<10); }
    std::printf("Honor Wi-Fi clocks-ready prefix: %u fault positions before/after writes; PERST low, no PHY, endpoint or DMA.\n",2*clocked.ops);
    std::printf("Honor Wi-Fi WLAN-released prefix: %u fault positions before/after writes; PERST low, no clocks, endpoint or DMA.\n",2*released.ops);
    std::printf("Honor Wi-Fi reset-low prefix: %u fault positions before/after writes; no WLAN release, clocks, endpoint or DMA.\n",2*prefixCount);
    std::printf("Honor Wi-Fi link: ordered PCIe/PHY, %u IO failures before/after side effects, timeouts, identity and no-DMA checks passed\n",2*count);
}
