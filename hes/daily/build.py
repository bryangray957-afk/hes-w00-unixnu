"""Build HES-W00 device services in the private display archive. Keep all
changes out of the Iceland, Sheng and XNU source checkouts."""
from pathlib import Path
import hashlib,json,os,runpy,subprocess,sys,time
here=Path(__file__).resolve().parent
root=here.parents[1]
pkg=root/'iceland/package'
shared=root/'sheng/package'
wifi=pkg/'wifi'
audio=pkg/'audio'
bt=root/'sheng/drivers/QcaBluetooth'
work=Path(os.environ['HES_DAILY_WORK']).resolve()
sys.path.insert(0,str(here))

def once(s,a,b):
    if s.count(a)!=1:raise ValueError('vendor code changed: '+repr(a))
    return s.replace(a,b)

def region(s,a,b,body=''):
    left=s.index(a)
    return s[:left]+body+s[s.index(b,left+len(a)):]

def bsd(env,src,out,flags):
    # Iceland build_bluetooth.py: qbt_tty and firmware vnode calls need the BSD headers.
    tree=env['tree']
    rec=json.loads((tree/'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/bsd/DEVELOPMENT/kern_exec.o.json').read_text().strip().rstrip(','))
    old=rec['directory'].split('/upstream/out/hes/')[0]+'/'
    cmd=[]; skip=False
    for i,item in enumerate(rec['arguments']):
        if item=='-Xclang' and rec['arguments'][i+1].startswith('-W'):
            skip=True;continue
        if skip:skip=False;continue
        if item in ('-o','-MF','-MT','-MQ','-MJ'):
            if item=='-o':cmd+=['-o',str(out)]
            skip=True;continue
        if item in ('-MD','-MMD','-MP') or item.startswith('-W'):continue
        cmd.append(str(src) if item==rec['file'] else item.replace(old,str(root)+'/'))
    cmd+=['-Wall','-Wextra','-Werror','-Wno-unused-parameter','-Wno-unused-but-set-variable',
          '-Wno-sign-compare','-Wno-missing-designated-field-initializers',*flags]
    env['run'](cmd,cwd=rec['directory'].replace(old,str(root)+'/'))

def firmware():
    s=(audio/'IcelandAdspFirmware.c').read_text()
    # Never open a UFS partition from an accessory driver. A single read-only
    # image supplied with this build carries the audited firmware files.
    s=region(s,'extern int native_ufs_part_find','int sheng_fw_open(const char *path, void **handle, uint64_t *size)\n{',
             'struct iceland_fw_handle { vnode_t vnode; };\n')
    s=region(s,'    if (strncmp(path, "modem:"','        vfs_context_t ctx = vfs_context_kernel();',
             '''    if (strncmp(path,"/private/var/firmware/",22u) || strnstr(path,"..",128)) {
        IOFree(fw,sizeof(*fw)); return EINVAL;
    }
    {
''')
    s=region(s,'    if (fw->modem) return','    vfs_context_t ctx = vfs_context_kernel();')
    return once(s,'    if (fw->modem) IOFree(fw->modem, sizeof(struct iceland_modem_image));','')

def adsp(sensor_rail=False):
    s=(audio/'IcelandAdspProbe.cpp').read_text()
    # The same allocation expression is used on the failed registration
    # path. All non-IPCRTR clients retain their normal fixed stride.
    s=once(s,'#include "QcomGlink.h"','#include "QcomGlink.h"\n#include "HesQshIntents.h"')
    extent='(vm_size_t)intent_size * intent_count'
    if s.count(extent)!=2:raise ValueError('unexpected ADSP GLINK storage layout')
    s=s.replace(extent,'hes_rx_bytes(name,intent_size,intent_count)')
    # The DSP retains TCS1 and its wait loop. TCS0 users share its summary
    # SPI, so service their completion without taking the DSP client lock.
    s='#include "HesRsc.h"\n'+s
    s=once(s,'void rscIrq(void *) {','void rscIrq(void *) {\n    hes_rsc_irq(gRsc.va);')
    enable='        wr(gRsc, kRscTcs + 0, rd(gRsc, kRscTcs + 0) | gRscIrqBits);'
    if s.count(enable)!=2:raise ValueError('ADSP RSC interrupt ownership changed')
    s=s.replace(enable,'        if (!hes_rsc_enable_dsp(gRsc.va)) { gTcs=-1; return false; }',1)
    s=s.replace(enable,'''        if (!hes_rsc_enable_dsp(gRsc.va)) {
            gTcs=-1;
            if (gRpmhLock) IOLockUnlock(gRpmhLock);
            return -1;
        }''')
    # No lock allocation or thread creation failure may count as a
    # started worker. The single services owner retries only before spawn.
    s=once(s,'extern "C" void iceland_adsp_start(unsigned mode)',
             'extern "C" bool iceland_adsp_start(unsigned mode)')
    s=once(s,'    thread_t th = nullptr;\n    kern_return_t kr = kernel_thread_start(adspWorker',
           '    if (!gClientLock || !gRpmhLock) return false;\n    thread_t th = nullptr;\n    kern_return_t kr = kernel_thread_start(adspWorker')
    s=once(s,'    else IOLog("iceland-adsp: kernel_thread_start FAILED kr=0x%x\\n", kr);',
             '    else IOLog("iceland-adsp: kernel_thread_start FAILED kr=0x%x\\n", kr);\n    return kr==KERN_SUCCESS;')
    s=once(s,'kAdspSize = 0x5000000ULL','kAdspSize = 0x8980000ULL')
    s=once(s,'const char *sources[2] = { "modem:", "/private/var/firmware/audio" };',
             'const char *sources[1] = { "/private/var/firmware/audio" };')
    s=once(s,'for (unsigned s = 0; s < 2u; ++s)','for (unsigned s = 0; s < 1u; ++s)')
    s=once(s,'extern "C" {','extern "C" void sheng_qrtr_start(void);\nextern "C" {')
    # Apply IPCRTR and FastRPC on the first poll, like the audio client.
    s=once(s,'    gGlinkStarted = true;', '    sheng_qrtr_start();\n    gGlinkStarted = true;')
    if sensor_rail:
        # TCS1 and its completion path are already live here. Set up the
        # shared rail before the sensor PD starts discovering I2C devices.
        s='#include "HesSensorRail.h"\nextern "C" void hes_record(const char *);\n'+s
        s=once(s,'bool startGlink() {','''bool startGlink() {
    unsigned result=6;
    if (!gRpmhLock) gRpmhLock=IOLockAlloc();
    if (gRpmhLock && gTcs==1 && gRsc.va && gRscIrqBits==2) {
        IOLockLock(gRpmhLock);
        result=hes::sensorSupply(rpmhLookupLocked("L1B_E0"),[](){
            const uint32_t base=kRscTcs+gLayout.tcs_stride;
            const uint32_t status=rd(gRsc,base+gLayout.status);
            return status!=~0u && (status&1u) && !rd(gRsc,base+gLayout.cmd_enable) &&
                   !(rd(gRsc,kRscTcs+gLayout.irq_status)&2u);
        },rpmhSendOneLocked);
        IOLockUnlock(gRpmhLock);
        if(!result)IOSleep(5);
    }
    {
        char row[64];
        snprintf(row,sizeof row,"MARK DAILY RGBRAIL %u 1800 5",result);
        hes_record(row);
    }''')
    return s

def power():
    s=(pkg/'power/IcelandWcnPower.cpp').read_text()
    s=s[:s.index('// Switch SM8850P PMIH0108')]
    s=region(s,'int voteUsbRails()', 'int spmiWait(')
    s=region(s,'int enableSleepClkGpio()', 'int setBtResetGpio(')
    s=region(s,'extern "C" void iceland_wcn_power_dump(const char *tag) {','extern "C" int iceland_wcn_bt_reset(')
    s=region(s,'extern "C" int iceland_usb_power_get(void) {','extern "C" int iceland_wcn_power_get(')
    s=once(s,'        (void)enableSleepClkGpio();','')
    s=once(s,'    { "S2J_E1", "smpj2", 1000 },','    { "S7G_E0", "smpg7", 960 },\n    { "S2J_E1", "smpj2", 1012 },')
    s=once(s,'{ "S7F_E0", "smpf7", 1340 }, // live.dts vdd-wlan-rfa2 max=1340mV','{ "S7F_E0", "smpf7", 1352 }, // HES 1352..1400 mV')
    s=s.replace(' // live.dts vdd-wlan-dig max=1000mV (AON/WLMX/RFA_0P9 headroom)','')
    probe=s[s.index('    uint32_t foundMask = 0;'):s.index('        sendActive(res.address + 8u')]
    s=once(s,probe,'''    for (unsigned i=0;i<7;i++) {
        QcomRpmhResource res={};
        res.address=addrs[i];
''')
    anchor='    rscW.va[kRscTcs / 4] |= tcsBit;'
    start=s.index(anchor)
    s=s[:start]+probe+'''    }
    if (foundMask!=0x7f) {
        unmapWin(rscW); IOFree(db,kCmdDbSize);
        return -13;
    }
'''+s[start:]
    # Keep the upstream regulator lists and sequencing. Both WCN and
    # PCIe0 use the shared DRV2 sender; never continue a partial vote.
    s='#include "HesRsc.h"\n'+s
    s=once(s,'constexpr uint32_t kRscTcs    = 0x0d00u;', '')
    for prefix in ('rpmhAck','ack'):
        start=s.index('    const QcomRscLayout layout = qcom_rsc_layout(drvId);')
        end=s.index('    };',s.index(anchor,start))+len('    };')
        before=s[s.index('    uint32_t foundMask',start):s.index(anchor,start)] if prefix=='rpmhAck' else ''
        if not before:start=s.rindex('    const uint32_t drvId = rscW.va[0];',0,start)
        s=s[:start]+before+f'''    unsigned {prefix}Ok=0,{prefix}To=0;
    auto sendActive=[&](uint32_t addr,uint32_t val){{
        if({prefix}To)return;
        if(hes_rsc_vote(rscW.va,&addr,&val,1))++{prefix}Ok;
        else ++{prefix}To;
    }};'''+s[end:]
    if 'kRscTcs' in s or 'qcom_rpmh_active_request' in s:raise ValueError('unguarded WCN RSC access')
    s=once(s,'uint32_t addrs[6]','uint32_t addrs[7]')
    s=once(s,'return foundMask ? 0 : -2;','return foundMask==0x7fu && !rpmhAckTo ? 0 : -2;')
    s=once(s,'if (radio == ICELAND_WCN_BT && !gBtGpioUp)', 'if (!rc && radio == ICELAND_WCN_BT && !gBtGpioUp)')
    s=once(s,'if (brc == 0) {\n            gBtGpioUp', 'if (brc != 0) rc=brc;\n        if (brc == 0) {\n            gBtGpioUp')
    s=once(s,'!mapWin(chnlOwner1, kSpmiChnlOwner1, 0x8000)) {',
           '!mapWin(chnlOwner1, kSpmiChnlOwner1, 0x8000)) {\n        unmapWin(core);unmapWin(chnlMap);unmapWin(chnlOwner1);')
    return ''.join(line for line in s.splitlines(True) if not any(k in line for k in
                    ('kSpmiChnlOwner0','kSleepClkPpid','gUsbRailsUp','gVideoRailsUp')))

def stream_header():
    # Iceland still plans the route and checks/configures its existing CB.
    # All SMR/S2CR changes must use the same owner as storage, USB and touch.
    s=(pkg/'common/IcelandSmmuBypass.h').read_text()
    s=once(s,'#include <stdint.h>', '''#include <stdint.h>
extern "C++" {
#include "HesRoutes.h"
}
extern "C" bool hes_service_route(unsigned,unsigned,unsigned,bool,bool);''')
    s=once(s,'{if (p.slot == 0xffffffffu) p.slot = i; continue;}', '''{
            if (p.slot == 0xffffffffu &&
                hes::ServiceRoutes::freeSlot(i,smr,io->rd(io->ctx,0xc00+4*i))) p.slot = i;
            continue;
        }''')
    s=once(s,'    if (p->error) return p->error;', '''    if (p->error) return p->error;
    if (p->bank!=80 || p->pages!=128 || p->slot<6 || p->slot>=116 || stream>=0x8000 || mask>1 ||
        hes::ServiceRoutes::index(0x80000000u | (unsigned(mask)<<16) | stream)==hes::ServiceRoutes::count)
        return "unexpected HES stream";''')
    s=region(s,'    if (!p->reuse) {','    if (io->rd(io->ctx, 0x800 + 4 * p->slot)', '''    if (!hes_service_route(p->slot,smrVal,p->bank,p->reuse!=0,false))
        return "HES stream ownership";
''')
    # Only WLAN tears down a late mapping. The owner restores the old
    # disabled target after checking both the slot and the SID.
    s=region(s,'    io->wr(io->ctx, 0x800 + 4 * p->slot, 0u);','\n}', '''    (void)hes_service_route(p->slot,hes::ServiceRoutes::wlanMatch,p->bank,false,true);''')
    assert 'io->wr(io->ctx, 0x800' not in s and 'io->wr(io->ctx, 0xc00' not in s
    return s

def radio(dest):
    # GEN3 single-lane QMP settings come from this tablet, including delay_us.
    if os.getenv('HES_PUBLIC_CI')=='1':
        phy=(wifi/'IcelandPciePhyTable.h').read_text().split('static const IcelandPciePhyReg kIcelandPcie0PhySeq')[0]
        (dest/'IcelandPciePhyTable.h').write_text(
            phy
            + 'extern "C" {\n'
            + 'extern IcelandPciePhyReg hes_wifi_phy_seq[256];\n'
            + 'extern uint32_t hes_wifi_phy_count;\n'
            + 'IcelandPciePhyReg hes_wifi_phy_seq[256] = {};\n'
            + 'uint32_t hes_wifi_phy_count = 0;\n'
            + '}\n')
    else:
        cells=[int(x,16) for x in subprocess.check_output(['fdtget','-tx',root/'private/live.dtb',
                  '/soc/pcie@1c00000','qcom,phy-sequence'],text=True).split()]
        assert len(cells)%3==0 and cells[:3]==[0x1440,3,0]
        rows=list(zip(*[iter(cells)]*3))
        assert rows[-2:]==[(0x1400,0,0),(0x1444,3,0)]
        assert all(o%4==0 and o<0x2000 and max(v,u)<256 for o,v,u in rows)
        phy=(wifi/'IcelandPciePhyTable.h').read_text().split('kIcelandPcie0PhySeq[] = {')[0]
        (dest/'IcelandPciePhyTable.h').write_text(phy+'kIcelandPcie0PhySeq[] = {\n'+
              ''.join('    { %#x, %#x, %d },\n'%r for r in rows[:-2])+'};\n')
    p=(wifi/'IcelandWifiPcie.inc').read_text()
    if os.getenv('HES_PUBLIC_CI')=='1':
        p=once(p,
               'for (unsigned i = 0; i < sizeof(kIcelandPcie0PhySeq) / sizeof(kIcelandPcie0PhySeq[0]); ++i) {',
               'for (unsigned i = 0; i < hes_wifi_phy_count && i < 256u; ++i) {')
        p=p.replace('kIcelandPcie0PhySeq[i]','hes_wifi_phy_seq[i]')
    p=once(p,'0x110e17cbu','0x110717cbu')
    (dest/'IcelandWifiPcie.inc').write_text(p)
    pw=(wifi/'IcelandWifiPower.inc').read_text()
    # HES has no host-SOL and no reset ownership of Bluetooth from WLAN.
    pw=once(pw,'    writeGpioCfg(kGpioHostSol, (1u << 6) | 1u);','')
    pw=once(pw,'    if (iceland_wcn_bt_reset) (void)iceland_wcn_bt_reset(false);','')
    (dest/'IcelandWifiPower.inc').write_text(pw)
    dma=(wifi/'IcelandWifiDma.inc').read_text()
    dma=once(dma,'bool wifiSmmuMap() {','bool wifiSmmuMap() {\n    HesSmmuGuard lock;')
    dma=once(dma,'void wifiSmmuQuiesce(uint32_t d) {','void wifiSmmuQuiesce(uint32_t d) {\n    HesSmmuGuard lock;')
    (dest/'IcelandWifiDma.inc').write_text(dma)
    s='#include "HesSmmuGuard.h"\n'+(wifi/'IcelandWifiRuntime.cpp').read_text()
    s=once(s,'#include "../common/IcelandSmmuBypass.h"','#include "IcelandSmmuBypass.h"')
    # This board ships kiwi v1 trace settings and has no separate aux image.
    s=once(s,'srcPath = "modemraw:image/peach/aux_ucode20.elf";','return -1;')
    s=once(s,'qdss_trace_config_v2.cfg','qdss_trace_config_v1.cfg')
    s=once(s,'extern volatile int native_gpu_addon_stage;','')
    s=region(s,'    // Wait for NGPUADD2 VFS addon mount','    if (!wifiArenaInit()')
    s=s.replace('modemraw:image/peach/','/private/var/firmware/kiwi/')
    s=s.replace('/private/var/ngpu/firmware/wifi/peach/','/private/var/firmware/kiwi/hes_').replace('kiwi/hes_bdwlan.elf','kiwi/hes_w00_bdwlan.elf')
    s=once(s,'if (!PE_parse_boot_argn("wifi", &mode, sizeof(mode)) || mode == 0u) return;', 'mode=3u;')
    s=''.join(l for l in s.splitlines(True) if 'opd2513_ufs_heartbeat_flush' not in l)
    s=once(s,'volatile uint32_t native_wifi_stats[29] = {};','volatile uint32_t native_wifi_stats[29] = {};\nunsigned hes_wifi_session=0;')
    s=once(s,'            iceland_power_log("iceland-wifi: status t=', '''            __atomic_store_n(&hes_wifi_session,(cs.active_session?1u:0u) |
                (nw_wifi_stats.scans?2u:0u) | (st.state==NW_STA_UP?4u:0u),__ATOMIC_RELEASE);
            iceland_power_log("iceland-wifi: status t=''')
    # Sheng's station state machine owns link loss. An idle receive
    # counter alone cannot distinguish sleep, a quiet AP and a lost link.
    s=region(s,'    uint64_t rxWdMovedMs =','    uint32_t rxWdFrames =')
    s=once(s,'    uint32_t rxWdFrames = 0u, rxWdScans = 0u;','')
    s=region(s,'            // RX stall watchdog:', '            rxWdPassMs = now;')
    s=once(s,'            rxWdPassMs = now;','')
    # The earliest mission-mode callback only observes the boot survey.
    # en0 installs the full event table, including cache changes, later.
    s=once(s,'void onScanDone() {','void onScanDone(int success) {\n    if(!success)return;')
    return once(s,'onScanDone, nullptr,','onScanDone, nullptr, nullptr, nullptr,')

def net():
    from net_port import transport,control
    s=(wifi/'IcelandWifiNet.cpp').read_text().replace('0x600','0x900')
    s=transport(s)
    s=once(s,'extern "C" int sheng_wifi_file(const char *name, const uint8_t **data, size_t *size);','''#include "HesJoin.h"
extern "C" {
unsigned hes_join_state=0;
#ifdef HES_M6_WIFI
bool hes_read_saved_wifi(uint8_t *,unsigned);
#endif
int sheng_fw_open(const char *,void **,uint64_t *);
int sheng_fw_read(void *,uint64_t,void *,size_t);
void sheng_fw_close(void *);
}
#include "HesPanel.h"''')
    s=region(s,'// IOKit\'s busy services:', '// While joined, every 10 s:')
    s=region(s,'// Unattended testing:','}  // namespace',(here/'HesJoin.inc').read_text()+'\n')
    s=''.join(line for line in s.splitlines(True) if 'gKeepJoin' not in line)
    # The guest has a fresh Data volume. Do not override a power-off
    # request, even during the initial scan.
    s=region(s,'      static bool gSawPowerOn = false;','      gUserJoin = true; gPower =',
             '      const uint64_t nowMs=continuous_ms();\n')
    s=once(s,'gUserJoin = true; gPower = in[2] != 0;', 'gPower = in[2] != 0;')
    s=region(s,'  // The unattended test join (wifi-aj=2)', '  const bool pending =', '''  // Ignore only a no-op leave on an empty interface. A real power
  // change, manual join or departure always cancels the boot join.
  if(gPower && !__atomic_load_n(&gUserJoin,__ATOMIC_ACQUIRE) &&
       !__atomic_load_n(&gJoinPending,__ATOMIC_ACQUIRE)){
    nw_wifi_status prior{};nw_wifi_status_get(&prior);
    if(prior.state<NW_STA_AUTH)return;
  }
''')
    s=s.replace('gUserJoin = true;','__atomic_store_n(&gUserJoin,true,__ATOMIC_RELEASE);')
    s=once(s,'bool gUserJoin;', '''hes::BootLink hesBootLink{};
bool hesJoinArmed,hesJoinRunning,hesPaused;
void autoJoin(void *,wait_result_t);
void hesJoinEvent(unsigned kind,int detail){
    char line[80];
    snprintf(line,sizeof line,"MARK DAILY JOIN %u %d %u",kind,detail,
             unsigned(__atomic_load_n(&hes_join_state,__ATOMIC_ACQUIRE)));
    hes_record(line);
}
bool gUserJoin;''')
    # Match Sheng WifiNet kPower. nw_wifi_power() also drops the link,
    # clears the pending join and resets the scan, even on repeated ON.
    s=once(s,'      gPower = in[2] != 0;', '''      const bool wasOn=gPower,next=in[2]!=0;
      nw_wifi_status raw{};nw_wifi_status_get(&raw);
      if(next==wasOn && (!next || raw.state!=NW_STA_OFF)){
          post_event(kEvPowerChanged,nullptr,0);
          return 0;
      }
      if(wasOn && !next)hesPaused=hesBootLink.canRestore() ||
            ((__atomic_load_n(&hesJoinArmed,__ATOMIC_ACQUIRE)
            || __atomic_load_n(&hesJoinRunning,__ATOMIC_ACQUIRE))
            && !__atomic_load_n(&gUserJoin,__ATOMIC_ACQUIRE));
      if(!wasOn && next && hesPaused){
          hesPaused=false;
          __atomic_store_n(&gUserJoin,false,__ATOMIC_RELEASE);
          __atomic_store_n(&hesJoinArmed,true,__ATOMIC_RELEASE);
      }
      hesJoinEvent(1,next);
      gPower = next;''')
    s=once(s,'  post_link(result == NW_RES_OK);','''  const bool bootJoin=pending && !__atomic_load_n(&gUserJoin,__ATOMIC_ACQUIRE);
  if(bootJoin && result==NW_RES_OK)hesBootLink.up(continuous_ms());
  post_link(result == NW_RES_OK);''')
    s=once(s,'  if (pending) post_association_result();\n  if (result == NW_RES_OK)',
           '  if (pending && (!bootJoin || result==NW_RES_OK)) post_association_result();\n  if (result == NW_RES_OK)')
    s=once(s,'    case kDisassociate: case kDeauth: log(6, "wifi-net: leave"); disconnect_user(); return 0;',
           '''    case kDisassociate: case kDeauth:
      if(hesBootLink.keep(continuous_ms(),gPower && st.state==NW_STA_UP &&
            !__atomic_load_n(&gUserJoin,__ATOMIC_ACQUIRE) &&
            !__atomic_load_n(&gJoinPending,__ATOMIC_ACQUIRE))){
          hesJoinEvent(7,type);
          return 0;
      }
      hesJoinEvent(8,type);
      disconnect_user(); return 0;''')
    s=once(s,'int error = drain_disconnect();','hesJoinEvent(9,current.state); int error = drain_disconnect();')
    s=once(s,'__atomic_store_n(&gUserJoin,true,__ATOMIC_RELEASE); gLinkSuppressed = false;',
           'hesBootLink.manual(); __atomic_store_n(&gUserJoin,true,__ATOMIC_RELEASE); gLinkSuppressed = false;')
    s=once(s,'  nw_wifi_disconnect();','  hesBootLink.cancel();\n  nw_wifi_disconnect();')
    s=once(s,'  nw_wifi_disconnect();','  hesJoinEvent(2,gPower);\n  nw_wifi_disconnect();')
    s=once(s,'void on_link_lost(int reason) {','void on_link_lost(int reason) {\n  hesJoinEvent(3,reason);')
    s=once(s,'void on_connect_done(int result) {','void on_connect_done(int result) {\n  hesJoinEvent(4,result);')
    # Serialize manual ownership before modifying the pending association.
    # Do not hold gLock across callbacks, post_event or drain_disconnect.
    s=once(s,'  const bool pending = __atomic_exchange_n(&gJoinPending, false, __ATOMIC_ACQ_REL);\n  __atomic_store_n(&gUserJoin,true,__ATOMIC_RELEASE); gLinkSuppressed = true;',
           '  hesClaimManual();\n  const bool pending = __atomic_exchange_n(&gJoinPending, false, __ATOMIC_ACQ_REL);\n  gLinkSuppressed = true;')
    s=once(s,'      gAssocResult = kAssocPending; gAssocModern = rq.req_len == sizeof(assoc_request27);',
           '      hesClaimManual();\n      gAssocResult = kAssocPending; gAssocModern = rq.req_len == sizeof(assoc_request27);')
    s=once(s,'hesBootLink.manual(); __atomic_store_n(&gUserJoin,true,__ATOMIC_RELEASE);','hesBootLink.manual();')
    s=once(s,'bool gUserJoin;', '''bool gUserJoin;
void hesClaimManual(){
    if(gLock)lck_mtx_lock(gLock);
    __atomic_store_n(&gUserJoin,true,__ATOMIC_RELEASE);
    if(gLock)lck_mtx_unlock(gLock);
}
''')
    gate='uint32_t aj = 0; PE_parse_boot_argn("wifi-aj", &aj, sizeof aj);'
    assert s.count(gate)==2 and 'join.txt' not in s
    if all(os.getenv(k)=='1' for k in ('HES_REUSE_M6','HES_EXTERNAL_SEED','HES_WIFI_PERSONAL')):
        s='#define HES_M6_WIFI 1\n'+s
    return control(s.replace(gate,'constexpr bool aj='+('true' if os.getenv('HES_WIFI_PERSONAL')=='1' else 'false')+';'))

def bluetooth_tty():
    # Hold the open generation and the dequeued bytes under the same lock.
    # A rapid close/reopen may be invisible to a polling worker.
    s=(bt/'src/qbt_tty.c').read_text()
    # The Mac client records its terminal settings. Only the ROM loader
    # changes hardware baud. Align early TTY and ADT with the live handoff.
    s=once(s,'.boot=-1,.speed=115200}', '.boot=-1,.speed=3200000}')
    # Keep controller setup, devfs publication, user opens and actual
    # H4 byte transfer independently observable. No client identifiers.
    s=once(s,'volatile uint32_t qbt_transport_activity[4];','''volatile uint32_t qbt_transport_activity[4];
uint32_t hes_bt_tty_stats[7];
static inline void hes_tty_inc(unsigned index,unsigned count){
    __atomic_fetch_add(hes_bt_tty_stats+index,count,__ATOMIC_RELAXED);
}''')
    s=once(s,'    bool made=bt_tty.node!=NULL;', '''    bool made=bt_tty.node!=NULL;
    __atomic_store_n(&hes_bt_tty_stats[0],made?3u:bt_tty.major>=0?2u:1u,__ATOMIC_RELEASE);''')
    s=once(s,'    if(bt_tty.open){lck_mtx_unlock(&bt_tty_lock);return EBUSY;}',
           '''    if(bt_tty.open){hes_tty_inc(1,1);lck_mtx_unlock(&bt_tty_lock);return EBUSY;}''')
    s=once(s,'    if(!error && boot>0)error=bt_tty_power_on();',
           '''    if(!error && boot>0)error=bt_tty_power_on();
    __atomic_store_n(&hes_bt_tty_stats[2],(uint32_t)error,__ATOMIC_RELEASE);
    if(!error)hes_tty_inc(3,1);''')
    s=once(s,'    bt_tty.closing=true;','    bt_tty.closing=true;hes_tty_inc(4,1);')
    s=once(s,'        error=uiomove((const char *)chunk,(int)n,uio);',
           '''        error=uiomove((const char *)chunk,(int)n,uio);
        if(!error)hes_tty_inc(5,n);''')
    s=once(s,'        if(!error) bt_tty_fifo_put(bt_tty.tx,bt_tty.tx_head,&bt_tty.tx_len,chunk,n);',
           '''        if(!error){
            bt_tty_fifo_put(bt_tty.tx,bt_tty.tx_head,&bt_tty.tx_len,chunk,n);
            hes_tty_inc(6,n);
        }''')
    old='uint32_t qbt_transport_tx_take(uint8_t *data,uint32_t max)'
    s=once(s,old,'''static uint32_t hes_tty_generation;
int hes_bt_epoch_active(uint32_t);
int hes_bt_epoch_active(uint32_t epoch){
    lck_mtx_lock(&bt_tty_lock);
    int active=bt_tty.open && !bt_tty.closing && !bt_tty.boot && hes_tty_generation==epoch;
    lck_mtx_unlock(&bt_tty_lock);
    return active;
}
uint32_t hes_bt_tx_take(uint8_t *,uint32_t,uint32_t *);
uint32_t qbt_transport_tx_take(uint8_t *data,uint32_t max)
{
    uint32_t session;
    return hes_bt_tx_take(data,max,&session);
}
uint32_t hes_bt_tx_take(uint8_t *data,uint32_t max,uint32_t *session)''')
    s=once(s,'    uint32_t n=bt_tty.tx_len<max?', '    *session=hes_tty_generation;\n    uint32_t n=bt_tty.tx_len<max?')
    s=once(s,'    bt_tty.open=true;bt_tty.closing=false;',
                '    ++hes_tty_generation;\n    bt_tty.open=true;bt_tty.closing=false;')
    # Baldur R159. The Hamilton UART returns arbitrary byte ranges, so
    # classification and the control reserve apply at H4 boundaries only.
    s=once(s,'#define BT_TTY_FIFO 8192u','''#include "HesBtInput.h"
#define BT_TTY_FIFO HES_BT_RING
static uint8_t hes_rx_fifo[BT_TTY_FIFO],hes_tx_fifo[BT_TTY_FIFO];
static struct hes_bt_input hes_rx;
uint32_t hes_bt_frame_stats[6];
extern int hes_bt_private_ack(const uint8_t *);''')
    s=once(s,'    uint8_t rx[BT_TTY_FIFO],tx[BT_TTY_FIFO];','')
    s=region(s,'/* UART owner side.', 'uint32_t qbt_transport_tx_pending(void)', '''/* UART owner offers unaccepted bytes again after low water. */
uint32_t qbt_transport_receive(const uint8_t *data,uint32_t n)
{
    if(!n || !data)return 0;
    lck_mtx_lock(&bt_tty_lock);
    uint32_t before=bt_tty.rx_len;
    unsigned accept=bt_tty.open && !bt_tty.closing && !bt_tty.boot;
    hes_rx.local_reply=hes_bt_private_ack;
    uint32_t used=hes_bt_receive(&hes_rx,hes_rx_fifo,bt_tty.rx_head,&bt_tty.rx_len,
                                 data,n,accept,&bt_tty.rx_dropped);
    if(before!=bt_tty.rx_len)bt_tty_wake_readers();
    const unsigned count[]={hes_rx.events,hes_rx.advertisements,hes_rx.shed,hes_rx.full,
                            hes_rx.acl,hes_rx.other};
    for(unsigned i=0;i<6;i++)__atomic_store_n(hes_bt_frame_stats+i,count[i],__ATOMIC_RELAXED);
    lck_mtx_unlock(&bt_tty_lock);
    return used;
}
''')
    s=s.replace('bt_tty.tx,','hes_tx_fifo,').replace('bt_tty.rx,','hes_rx_fifo,')
    reset='bt_tty.rx_head=bt_tty.rx_len=bt_tty.tx_head=bt_tty.tx_len=0;'
    if s.count(reset)!=3 or s.count('struct timespec timeout={30,0};')!=3:
        raise ValueError('Recheck Hamilton FIFO and slow firmware load timeouts')
    s=s.replace('struct timespec timeout={30,0};','struct timespec timeout={45,0};')
    s=s.replace(reset,'{hes_bt_flush(&hes_rx);'+reset+'}')
    s=once(s,'    if(!enabled || error){hes_bt_flush(&hes_rx);',
           '    if(!enabled || error){if(error)hes_bt_input_down(&hes_rx);else hes_bt_flush(&hes_rx);')
    s=once(s,'if(!what || (what&FREAD)) bt_tty.rx_head=bt_tty.rx_len=0;',
           'if(!what || (what&FREAD)){hes_bt_flush(&hes_rx);bt_tty.rx_head=bt_tty.rx_len=0;}')
    # Power requests on a working controller must not tear down a scan.
    # After a fault only a fresh open (or a request while closed) can
    # start another session. Do not revive a descriptor that got EIO.
    s=once(s,'static int bt_tty_power_on(void)','static int bt_tty_power_on(bool opening)')
    s=once(s,'boot>0)error=bt_tty_power_on();','boot>0)error=bt_tty_power_on(true);')
    s=once(s,'result=bt_tty_power_on();','result=bt_tty_power_on(false);')
    s=once(s,'    if(bt_tty.power_pending || !bt_ops.power)', '''    if(!bt_tty.boot){lck_mtx_unlock(&bt_tty_lock);return 0;}
    if(!opening && bt_tty.open && bt_tty.boot>0){lck_mtx_unlock(&bt_tty_lock);return EBUSY;}
    if(bt_tty.power_pending || !bt_ops.power)''')
    # An old power-off must not satisfy a new power-on waiter.
    return once(s,'    bt_tty.power_pending=false;bt_tty.power_result=error;\n    printf(',
                '    if(enabled || error){bt_tty.power_pending=false;bt_tty.power_result=error;}\n    printf(')

def bluetooth():
    s=(pkg/'bluetooth/IcelandBluetoothProbe.cpp').read_text()
    s='#include "HesBtHealth.h"\n#include "HesHamilton.h"\n#include "HesBtBridge.h"\n#include "HesBtRecovery.h"\n'+s
    s=once(s,'volatile uint32_t native_bt_stats[16] = {};','''volatile uint32_t native_bt_stats[16] = {};
uint32_t hes_bt_live[7] = {},hes_bt_health[55]={},hes_bt_recovery[6]={},hes_bt_board[3]={};
void read_random(void *,unsigned);
int hes_bt_epoch_active(uint32_t);
int hes_bt_private_ack(const uint8_t *);
extern unsigned hes_panel_dark;
uint32_t hes_bt_tx_take(uint8_t *,uint32_t,uint32_t *);''')
    s+='''\nextern "C" int hes_bt_private_ack(const uint8_t *e){
        return observedBt.address.ownsReply(e);
    }
    extern "C" void hes_bt_foreground(bool active){
        observedBt.foreground(active,nowMs());
    }
'''
    # Observe complete frames in the existing H4 parser. The radio worker
    # is the sole writer. Do not inspect the UART again, or modify packets.
    s=once(s,'void btH4Feed(BtH4Parser &p,','static hes::BtHealth observedBt{};\nvoid btH4Feed(BtH4Parser &p,')
    s=once(s,'            if (p.bodyRem == 0u) {','''            if (p.bodyRem == 0u) {
                if(!isRx && p.type==1)observedBt.tx(p.buf,p.hdrNeed,nowMs());''')
    s=once(s,'                btLeOnRxEvent(le, p.buf, total);','''                observedBt.rx(p.buf,total);
                btLeOnRxEvent(le, p.buf, total);
            } else if (!isRx && p.type==1 && total<=sizeof(p.buf)) {
                observedBt.tx(p.buf,total,nowMs());''')
    s=region(s,'struct BtTxFramer {','struct BtLeAssist {','using BtTxFramer=hes::BtBatch;\n')
    s=region(s,'void btTxSendFramed(', 'uint32_t uartRxDrain(', (here/'HesBtLive.inc').read_text()+'\n')
    s=region(s,'// Switch WCN786x + host GENI','// Disable WCN786x unsolicited',
             (here/'HesHamilton.inc').read_text()+'\n#include "HesBtTables.h"\n')
    s=region(s,'// Wait for an HCI event packet','// Scan arbitrary stream')
    s=region(s,'                // Step 1: HCI_Reset','                    // Step 2: Switch', '''                uint8_t rx[64]={};
                if(!hesHciReset(b->se.va,200)){
                    const uint8_t wake=0xfd;
                    if(uartTxBytes(b->se.va,&wake,1)){
                        IOSleep(10);
                        (void)uartRxDiscardMs(b->se.va,2);
                        (void)hesHciReset(b->se.va,200);
                    }
                }
                bool haveVersion=hesHciVersion(b->se.va);
                if(!haveVersion){
                    // Existing ROM XO divider fallback. Require a matching
                    // version completion here, just as after the baud switch.
                    wr32(b->se.va,kGeniMClk,(10u<<4)|1u);
                    wr32(b->se.va,kGeniSClk,(10u<<4)|1u);
                    IOSleep(5);
                    haveVersion=hesHciVersion(b->se.va);
                }
                if(haveVersion){
''')
    s=region(s,'                        static const uint8_t kHciReset[4]', '                        static const uint8_t kReadLocalV[4]')
    s=region(s,'                        bool resetOk = false;', '                        if (resetOk) {','''                        bool resetOk=false;
                        for(unsigned attempt=0;attempt<8 && !resetOk;++attempt){
                            (void)uartRxDiscardMs(b->se.va,2);
                            resetOk=hesHciReset(b->se.va,600);
                            if(!resetOk)IOSleep(100);
                        }
''')
    s=region(s,'bool sendTlvBlob(', 'void publishBluetoothService(', (here/'HesBtTransfer.inc').read_text()+'\n')
    s=once(s,'        if (radio && radio->init()) {',
           '        if(radio && !radio->init()){radio->release();return;}\n        if(radio){')
    s=region(s,'bool uartTxBytes(', '// Tighten macOS', (here/'HesBtUart.inc').read_text()+'\n')
    s=once(s,'                        (void)seSetBaud(b, 115200u);','''                        bool retry=seSetBaud(b,115200u);
                        (void)uartRxDiscardMs(b->se.va,10);
                        if(!retry || !hesHciVersion(b->se.va)){
                            return 9;
                        }''')
    s=once(s,'                    if (patchOk && nRc == 0', '                    if(patchOk)native_bt_stats[3]=12;\n                    if (patchOk && nRc == 0')
    s=once(s,'                    if (patchOk && nvmOk) {','                    if (patchOk && nvmOk) {\n                        native_bt_stats[3]=13;')
    s=once(s,'#include "qbt_transport.h"','#include <sys/errno.h>\n#include "qbt_transport.h"')
    # qbt_tty reserves -1 for pending. Wake readers on a failed attempt.
    s=once(s,'BtCtx *gBt = nullptr;', '''void btFailed(unsigned stage) {
    native_bt_stats[1]=stage;
    __atomic_store_n(&native_bt_stats[0],0xffffffffu,__ATOMIC_RELEASE);
    qbt_transport_boot_result(EIO,"hamilton",0);
}''')
    s=once(s,'    gBt = b;','')
    # HCI Reset alone does not identify a working controller. Only
    # report a ready radio after the post-reset probe publishes it.
    s=once(s,'                            native_bt_stats[0] = 3u;', '')
    s=once(s,'    IOSleep(3200);','')
    s=region(s,'    if (!b) return -1;\n    iceland_power_log("iceland-bt: btOnPower','    __atomic_store_n(&b->powerReq,',
             '''    const auto owner=__atomic_load_n(hes_bt_recovery,__ATOMIC_ACQUIRE);
    if(!b || !owner || owner==hes::Blocked)return EIO;
''')
    s=once(s,'        thread_deallocate(th);','''        thread_deallocate(th);
    else {
        __atomic_store_n(hes_bt_recovery,0u,__ATOMIC_RELEASE);
        btFailed(2);
        return false;
    }
    return true;''')
    s=region(s,'        // Wait for WCN786x Wi-Fi to finish','        // Power shared', '''        // Do not hold up BlueTool while waiting for ath12k configuration or scanning.
        for(unsigned w=0;cold && w<180;w++){
            int ws=(int32_t)__atomic_load_n(&native_wifi_stats[0],__ATOMIC_ACQUIRE);
            if(ws<0 || ws>=17)break;
            IOSleep(50);
        }
''')
    s=once(s,'        const int rstLoRc =','''        if(wcnRc)return 4;
        const int rstLoRc =''')
    s=once(s,'        for (unsigned g = 0; g < 4u; ++g) wr32(b->tlmmPins.va,',
        '''        if(rstLoRc)return 5;
        for (unsigned g = 0; g < 4u; ++g) wr32(b->tlmmPins.va,''')
    # GPIO18 is WCN_SW_CTRL on HES. Never replace that pinmux with a GPIO pull-down.
    s=region(s,'        Region tlmmWcn = {};','        IOSleep(100);')
    s=once(s,'iceland_wcn_bt_reset(true) : -38;', '''iceland_wcn_bt_reset(true) : -38;
                if(rstHiRc)return 6;''')
    addr='boardAddress' if os.getenv('HES_BT_PERSONAL')=='1' else 'nullptr'
    s=region(s,'                        // Patch NVM tag 17','                    if (patchBuf) IOFree(', f'''
                        const unsigned rf=
#ifdef HES_PUBLIC_CI_BT_RF_RUNTIME
                            (hesRf117Count==252u ? hes::hamiltonRf(nvmBuf,nvmLen,hesRf117) : 0u);
#else
                            hes::hamiltonRf(nvmBuf,nvmLen,hesRf117);
#endif
                        __atomic_store_n(hes_bt_board,0x2eu,__ATOMIC_RELEASE);
                        __atomic_store_n(hes_bt_board+1,rf,__ATOMIC_RELEASE);
                        nvmOk = rf && hes::hamiltonUart(nvmBuf,nvmLen,opBaudCode,{addr}) &&
                            sendTlvBlob(b->se.va,nvmBuf,nvmLen,true,nvmSegs,nvmSt);
                        __atomic_store_n(hes_bt_board+2,unsigned(nvmOk),__ATOMIC_RELEASE);
                    }}
''')
    s=once(s,'extern volatile int native_gpu_addon_stage;','')
    s=once(s,'                            while (uartRxDrain(b->se.va, trash, sizeof(trash)) > 0u) {}',
             '                            (void)uartRxDiscardMs(b->se.va,2);')
    s=region(s,'                    // Step 3: Load brhbtfw','                    auto loadVfsFile')
    s=once(s,'                    auto loadVfsFile =', '''                    native_bt_stats[13]=b->activeBaud;
                    uint8_t boardAddress[6]={};
                    auto loadVfsFile =''')
    s=s.replace('ngpu/firmware/bt/brhbtfw20.tlv','firmware/bt/hmtbtfw20.tlv').replace('ngpu/firmware/bt/brhbtnv20.bin','firmware/bt/hmtnv20.b2e')
    s=once(s,'if (!PE_parse_boot_argn("bt", &mode, sizeof mode) || mode == 0u) return;', 'mode=2u;')
    s=once(s,'    qbt_transport_boot_result(0, "wcn786x-brhbtfw20", b->activeBaud);',
           '''    return 0;
}
static unsigned btServe(BtCtx *b){''')
    s=once(s,'    // Configure hardware CTS/RTS flow control and attach', '''    if (!b->fwLoaded || !b->uartReady || !b->radio) {
        return 7;
    }
    // Configure hardware CTS/RTS flow control and attach''')
    # Split registration from hardware. Only the service thread creates
    # the frontend and the worker is started afterwards with that context.
    worker='void btWorker(void *arg, wait_result_t) {'
    alloc='    BtCtx *b = static_cast<BtCtx *>(IOMalloc(sizeof(BtCtx)));'
    end='    {\n        static const uint8_t kEarlyMac'
    setup=s[s.index(alloc):s.index(end)]
    setup=once(setup,'if (!b) { native_bt_stats[0] = 0xffffffffu; thread_terminate(current_thread()); return; }',
               'if (!b) { btFailed(1);return false; }')
    setup=once(setup,'    native_bt_stats[0] = 1u;',
               '    if(ttyRc){IOFree(b,sizeof(*b));btFailed(8);return false;}\n    native_bt_stats[0] = 1u;')
    s=region(s,alloc,'    if (!mapRegion(kGcc','''    BtCtx *b=hesFront;
    if(!b){btFailed(1);thread_terminate(current_thread());return;}
''')
    # Both macOS 26C5035r services select UART as 3. Read the board
    # declaration once for the IOService and the IODeviceTree node.
    assert (here.parent/'dts/daily.dtsi').read_text().count('transport-encoding = <3>;')==1
    s=once(s,'    IORegistryEntry *node = IORegistryEntry::fromPath("/arm-io/bluetooth", gIODTPlane);',
             '    uint32_t enc = 3u;\n    IORegistryEntry *node = IORegistryEntry::fromPath("/arm-io/bluetooth", gIODTPlane);')
    s=once(s,'        node->setProperty("transport-speed", &baud, 4);',
             '        node->setProperty("transport-encoding", &enc, sizeof enc);\n        node->setProperty("transport-speed", &baud, 4);')
    s=once(s,'            uint32_t enc = 1u;\n','')
    early=(here/'HesBtEarly.inc').read_text()
    if os.getenv('HES_BT_PERSONAL')=='1':early='#define HES_BT_PERSONAL 1\n'+early
    s=once(s,worker,early+'\nstatic bool prepareBt(){\n'+setup+'''
    hesFront=b;
    return true;
}
'''+worker)
    probe='extern "C" void iceland_bluetooth_probe(void) {'
    s=once(s,probe,'''extern "C" unsigned hes_bt_announce(){
    if(!hesFront && !prepareBt())return 0;
#ifdef HES_BT_PERSONAL
    hesBtPublishKnown(hesFront);
#endif
    return hesFront->radio?2u:1u;
}
'''+'''extern "C" bool iceland_bluetooth_probe(void) {
    if(!hesFront)return false;
    unsigned idle=0;
    if(!__atomic_compare_exchange_n(hes_bt_recovery,&idle,unsigned(hes::Starting),false,
                                    __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return true;
#ifdef HES_BT_PERSONAL
    if(!hesFront->radio)hesBtPublishKnown(hesFront);
#endif''')
    s=region(s,'        qbt_transport_boot_result(0, "wcn786x-brhbtfw20", 115200u);',
             '    (void)mapRegion(kQup3Cmn','        return 3;\n    }\n')
    s=region(s,'                            auto waitCmdComplete =', '                        }\n                    }\n                }', '''
                            auto query=[&](const uint8_t *request,unsigned length,hes::ControllerReply &reply){
                                if(!uartTxBytes(b->se.va,request,4))return false;
                                const uint64_t until=nowMs()+800;
                                do{
                                    unsigned n=uartRxDrain(b->se.va,rx,sizeof rx);
                                    if(n)reply.feed(rx,n,request[1]|(unsigned(request[2])<<8),length);
                                    else IODelay(100);
                                }while(!reply.fault && !reply.complete && nowMs()<until);
                                return reply.complete && !reply.fault;
                            };
                            hes::ControllerReply version{},identity{};
                            const bool validVersion=query(kReadLocalV,15,version);
                            native_bt_stats[14]=validVersion?1:(version.fault?2:3);
                            uint8_t mac[6]={};
                            const bool gotAddress=!version.fault && query(kReadBdAddr,13,identity);
                            if(gotAddress && hes::controllerAddress(identity.frame+7,mac)){
                                native_bt_stats[15]=1;
                            }else if(validVersion && !identity.fault && hes::validController(boardAddress)){
                                // Our .117 NVM already carries the verified local
                                // BD_ADDR in tag 2. Require NVM, Reset and version ACKs.
                                memcpy(mac,boardAddress,sizeof mac);
                                native_bt_stats[15]=gotAddress?2:3;
                            }else native_bt_stats[15]=identity.fault?4:5;
                            // Missing identity evidence is a retryable probe
                            // failure. Only a confirmed *different* identity
                            // can put this already-published radio in Blocked.
                            if(!hes::validController(mac)){
                                b->fwLoaded=false;
                            }else if(b->radio && memcmp(b->bdaddr,mac,6)){
                                native_bt_stats[15]=7;
                                b->fwLoaded=false;
                            }else{
                                publishBluetoothService(b,mac,b->activeBaud);
                                if(!b->radio)native_bt_stats[15]=6;
                            }
''')
    for i,step in enumerate(('const int wcnRc =','const int rstLoRc =','bool clkOk = false;',
            'const int rstHiRc =','b->uartReady = true;','if (switchBaud3200000(b)) {',
            'const int pRc = loadVfsFile','bool patchOk = false,','b->fwLoaded = true;'),1):
        s=once(s,step,'native_bt_stats[3]='+str(i)+'; '+step)
    s=once(s,'    uint8_t txBuf[1024];','''    uint8_t txBuf[hes::BtBatch::limit];
    uint64_t recentUntil=0,updateAt=0;
    uint32_t batches=0;''')
    s=once(s,'            btLeResetLinks(b->le);\n            qbt_transport_power_result',
           '''            btLeResetLinks(b->le);
            observedBt.close();
            b->le.txFramer.reset(0);
            b->le.txH4={};
            recentUntil=nowMs()+150;
            qbt_transport_power_result''')
    s=region(s,'            const uint32_t txN = qbt_transport_tx_take(', '        if (nowMs() - lastStatMs', '''            uint32_t epoch=0;
            const bool resume=observedBt.address.deferred;
            const uint32_t txN=resume?0:hes_bt_tx_take(txBuf,sizeof txBuf,&epoch);
            if(txN || resume){
                unsigned sent=0;
                if(!(resume?btTxResume(b,sent):btTxSendFramed(b,txBuf,txN,epoch,sent))){
                    return 10; // isolate, never replay an uncertain batch
                }
                txTotal+=sent;
                batches+=sent!=0;
                if(sent)activeWork=true;
            }
        }
        const auto at=nowMs();
        if(activeWork)recentUntil=at+150;
        if(at>=updateAt){
            updateAt=at+1000;
            auto &h=observedBt;
            h.expire(at);
            const uint32_t health[]={h.commands,h.replies,h.resets,h.lastOp,h.failed,h.status,h.late,h.lastLate,
                h.classic,h.legacy,h.extended,h.accepted,h.denied,h.scanOp,h.scanStatus,h.brReports,h.leReports,
                h.address.own,h.address.duplicate,h.address.guestOK,h.address.localSent,h.address.localOK,
                h.address.localStatus,h.address.started,h.address.aborted,
                (h.address.firstError<<8)|h.address.firstStatus,
                h.connectable,h.discoverable,h.inquiryDone,h.inquiryCancelled,
                h.access,h.units,h.mode,h.formats,h.filter,h.nameRequests,h.nameReplies,h.shortEir,
                h.adjustedMasks,h.brInputs,h.leInputs,h.appearances,h.responses,h.named,h.badAd,
                h.scan.kind,h.scan.interval,h.scan.window,h.scan.policy,
                h.requests(),h.focused,h.focusAccepted,h.brLinks,h.leLinks,h.directed};
            static_assert(sizeof health==sizeof hes_bt_health,"HES Bluetooth counters");
            for(unsigned i=0;i<sizeof health/sizeof health[0];++i)__atomic_store_n(&hes_bt_health[i],health[i],__ATOMIC_RELAXED);
            const unsigned open=qbt_transport_active();
            const uint32_t live[]={open|(unsigned(b->irqAttached)<<1)|(unsigned(b->rtsPaused)<<2),
                uint32_t(txTotal),uint32_t(rxTotal),batches,uint32_t(b->rxBackp),
                uint32_t(b->lineErrs),uint32_t(b->irqCount)};
            for(unsigned i=0;i<7;++i)__atomic_store_n(&hes_bt_live[i],live[i],__ATOMIC_RELAXED);
        }
''')
    s=once(s,'        if (!activeWork) {','''        if (!activeWork) {
            const unsigned idle=hes::btIdleMs(b->irqAttached,qbt_transport_active(),at<recentUntil,
                __atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)!=0);''')
    s=once(s,'qbt_transport_tx_pending() != 0u',
           '(!observedBt.address.deferred && qbt_transport_tx_pending() != 0u)')
    s=once(s,'qbt_transport_tx_pending() == 0u',
           '(observedBt.address.deferred || qbt_transport_tx_pending() == 0u)')
    s=once(s,'btWaitMs(b, 50u);','btWaitMs(b,idle);')
    s=once(s,'btWaitMs(b, 1u);','btWaitMs(b,b->rtsPaused || b->rxLen ? 1u : idle);')
    s=once(s,'qbt_transport_power_result(pr > 0, 0, "wcn786x-brhbtfw20", b->activeBaud);',
           'qbt_transport_power_result(pr > 0, 0, "hamilton", b->activeBaud);')
    s=region(s,worker,'    if (!mapRegion(kGcc + (kVoteOff',
             'static unsigned btBringUp(BtCtx *b,unsigned mode,bool cold){\n')
    s=once(s,'    bool uartReady;', '    bool engine;\n    bool uartReady;')
    s=once(s,'    IODeviceMemory *m = IODeviceMemory::withRange(phys, len);',
           '    if(r.va)return true;\n    IODeviceMemory *m = IODeviceMemory::withRange(phys, len);')
    s=once(s,'                // Full GENI UART FIFO setup',
           '                b->engine=true;\n                // Full GENI UART FIFO setup')
    s=once(s,'wr32(b->se.va, kGeniSeIrqEn, rd32(b->se.va, kGeniSeIrqEn) | 0xfu);',
           'wr32(b->se.va,kGeniSeIrqEn,b->irqAttached?0u:rd32(b->se.va,kGeniSeIrqEn)|0xfu);')
    s=once(s,'        if (rd32(b->se.va, kGeniSeIrqEn) == 0u &&',
           '        if (b->irqAttached)return 0;\n        if (rd32(b->se.va, kGeniSeIrqEn) == 0u &&')
    s=once(s,'        if (pr != 0) {','''        if(pr>0){
            qbt_transport_power_result(true,0,"hamilton",b->activeBaud);
        }else if(pr<0){''')
    s=once(s,'}  // namespace\n\nextern "C" unsigned hes_bt_announce',
           (here/'HesBtRecovery.inc').read_text()+'\n}  // namespace\n\nextern "C" unsigned hes_bt_announce')
    return s.replace('wcn786x-brhbtfw20','hamilton')

def rpc_header():
    # HES .117 ADSP qcom,dsp-iova-format=1. As on OPD2515, tag the
    # DSP-facing address at bit 56. Physical reservations stay below 4 GiB.
    s=(shared/'QcomFastrpcProto.h').read_text()
    s=once(s,'(QCOM_FASTRPC_SID_INDEX << 32)','(QCOM_FASTRPC_SID_INDEX << 56)')
    return s+'''
#ifndef HES_RPC_SERIAL_H
#define HES_RPC_SERIAL_H
// One outstanding invocation per channel. Listener setup and the receive
// loop have independent counters in Sheng so give them a shared wire ID.
struct HesRpcSerial {
    uint32_t seq=0;
    uint64_t pending=0;
    void prepare(QcomFastrpcMsg& msg){
        const uint32_t next=seq==UINT32_MAX?1u:seq+1u;
        msg.ctx=(uint64_t(next)<<16) | (1u<<8) | (msg.ctx&3u);
    }
    void sent(const QcomFastrpcMsg& msg){
        seq=uint32_t(msg.ctx>>16);
        pending=msg.ctx;
    }
    bool receive(uint64_t ctx){
        if(!pending || ctx!=pending)return false;
        pending=0;
        return true;
    }
};
#endif
'''

def rpc(dest,motion=False):
    from sensors import generate
    generate(shared,dest,motion)
    (dest/'HesFastrpcProto.h').write_text(rpc_header())
    s=(shared/'ShengFastRpc.cpp').read_text()
    s=once(s,'#include "QcomFastrpcProto.h"','#include "HesFastrpcProto.h"')
    if motion:
        if os.getenv('HES_PUBLIC_CI')=='1':
            s=once(s,'#include "ShengSensorsRegistryData.h"','''#include "ShengSensorsRegistryData.h"
extern "C" {
__attribute__((section("__DATA,__data"))) uint8_t hes_sns_blob[HES_SNS_BLOB_CAP] = {'H','E','S','S','N','S','0','1'};
__attribute__((section("__DATA,__data"))) uint32_t hes_sns_blob_len = 0xFFFFFFFFu;
__attribute__((section("__DATA,__data"))) uint32_t hes_sns_blob_count = 0xFFFFFFFFu;
__attribute__((section("__DATA,__data"))) char hes_sns_reg_cfg[4096] = "HESSNSCFG";
__attribute__((section("__DATA,__data"))) uint32_t hes_sns_reg_cfg_len = 0xFFFFFFFFu;
}''')
            s=once(s,'    sheng_sns_vfs_init(&gFrpc.vfs, kShengSensorRegFiles, kShengSensorRegFileCount,',
                   '''    const ShengSensorRegFile *hesSnsFiles = nullptr;
    const uint32_t hesSnsCount = hes_sns_load_runtime_files(&hesSnsFiles);
    sheng_sns_vfs_init(&gFrpc.vfs, hesSnsFiles, hesSnsCount,''')
            s=once(s,'native_fastrpc_stats[15] = static_cast<int32_t>(kShengSensorRegFileCount);',
                   'native_fastrpc_stats[15] = static_cast<int32_t>(hesSnsCount);')
        # The listener handles both registry file access and ADSP RPCs.
        # Count successful, nonempty directories and actual file hits only.
        s=once(s,'int flisReadCb(void *ctx,', '''extern "C" {
unsigned hes_sensor_io[12];
}
int flisReadCb(void *ctx,''')
        s=once(s,'    if (rc == 0) native_fastrpc_stats[5]', '''    // Only fixed-class totals leave the guest. Never emit a path or data.
    if (path && (rc || (outLen && *outLen))) {
        char norm[256];
        sheng_sns_norm_path(path,norm,sizeof norm);
        const char *file=sheng_sns_basename(norm);
        const size_t n=sheng_sns_len(file);
        unsigned slot=0;
        if (sheng_sns_eq_ci(norm,"proc/device-tree/honor_sensor_info/product_name"))
            slot=rc?5:4;
        else if (sheng_sns_starts_ci(file,"HES_honor_rgb_light.json") ||
                 sheng_sns_starts_ci(file,"honor_rgb_light"))slot=rc?6:2;
        else if (sheng_sns_starts_ci(file,"HES_bmi3x0_0.json") ||
                 sheng_sns_starts_ci(file,"bmi3x0"))slot=rc?7:3;
        else if (rc) {
            if(n>=3 && sheng_sns_eq_ci(file+n-3,".so"))slot=8;
            else if(sheng_sns_starts_ci(norm,"sys/") || sheng_sns_starts_ci(norm,"proc/"))slot=9;
            else if(sheng_sns_starts_ci(norm,"mnt/vendor/persist/sensors/") ||
                    sheng_sns_starts_ci(norm,"vendor/etc/sensors/"))slot=10;
            else slot=11;
        }
        if(slot)__atomic_add_fetch(hes_sensor_io+slot,1u,__ATOMIC_RELAXED);
    }
    if (rc == 0) native_fastrpc_stats[5]''')
        s=once(s,'    const int rc = sheng_sns_vfs_list_dir(&gFrpc.vfs, path, outNames, outLen);',
            '''    const int rc = sheng_sns_vfs_list_dir(&gFrpc.vfs, path, outNames, outLen);
    if (!rc && path && outLen && *outLen) {
        char dir[256];
        sheng_sns_norm_path(path,dir,sizeof dir);
        unsigned slot=sheng_sns_is_config_dir(dir)?0u:1u;
        __atomic_add_fetch(hes_sensor_io+slot,1u,__ATOMIC_RELAXED);
    }''')
    s=once(s,'void pumpTx()\n{','static HesRpcSerial serial;\nvoid pumpTx()\n{')
    s=once(s,'    if (sheng_adsp_send(gFrpc.ch,','    serial.prepare(gFrpc.msg);\n    if (sheng_adsp_send(gFrpc.ch,')
    s=once(s,'        native_fastrpc_stats[12] =','        serial.sent(gFrpc.msg);\n        native_fastrpc_stats[12] =')
    s=once(s,'    native_fastrpc_stats[1] = rv;','    if (!serial.receive(rctx)) return;\n    native_fastrpc_stats[1] = rv;')
    s=once(s,'                qcom_flis_shutdown(&gFrpc.flis);','                serial.pending = 0;\n                qcom_flis_shutdown(&gFrpc.flis);')
    s=once(s,'#include "AppsSmmuLock.h"','#include "HesSmmuGuard.h"')
    s=once(s,'    AppsSmmuLock guard;\n    if (!guard.ready()) return false;', '    HesSmmuGuard lock;')
    s=once(s,'#include "SmmuBypass.h"','#include "IcelandSmmuBypass.h"')
    # The Iceland stream helper only allocates unused slots or reuses
    # identical mappings, so do not invalidate unrelated live contexts.
    s=region(s,'    wr32(gFrpc.smmu.va, 0x070u, 0u);','    gFrpc.smmuCb = bank;',
             '    __asm__ volatile("dsb sy" ::: "memory");\n')
    s=once(s,'0x1003u, 0x1083u, 0x1063u','0x1003u, 0x1083u, 0x1043u, 0x1063u')
    s=s.replace('0xd0020000ull','0xafd20000ull').replace('0xd0030000ull','0xafd30000ull')
    s=region(s,'bool allocDma32(', 'bool setupDmaBuffers()')
    s=region(s,'    uint64_t overrideBase = 0;', '    if (dmaPa && heapPa &&')
    s=once(s,'return allocDma32(gFrpc.dma, QCOM_FASTRPC_PAGE_SIZE) && allocDma32(gFrpc.heap, kHeapBytes);','return false;')
    return s

def ambient_header():
    profile=(shared/'QcomQshAls.h').read_text()
    profile=once(profile,'300000u     /* 5 min pause after manual slider change */',
                 '3000u       /* HES: let the system slider settle for 3 seconds */')
    for old,new in ((15,4),(20,6)):
        profile=once(profile,f'c->last_target_mnits * {old}u',f'c->last_target_mnits * {new}u')
    assert profile.count('thresh > 5000u ? thresh : 5000u')==2
    return profile.replace('thresh > 5000u ? thresh : 5000u','thresh > 1500u ? thresh : 1500u')

def manual_qrtr():
    # Keep the audio, loader, charger and modem endpoints of the existing
    # image. There is no ambient-light consumer in the manual-only desktop.
    # Do not start a sensor PD, its listener or a data stream at QRTR attach.
    s=(shared/'ShengQrtr.c').read_text()
    s=region(s,'static const char *const kSensors[]','static const QcomPdDomain kDomainsAls[]')
    s=once(s,'kDomainsAls[]','kDomains[]')
    s=once(s,'{"msm/adsp/sensor_pd", 74, kSensors}', '{"msm/adsp/sensor_pd", 74, NULL}')
    s=region(s,'extern void sheng_als_attach','static QcomQrtr gQrtr;')
    s=region(s,'    const int useAls =','    const uint32_t n = qcom_servloc_answer',
             '    const QcomPdDomain *domains = kDomains;\n'
             '    const unsigned count = (unsigned)(sizeof kDomains / sizeof kDomains[0]);\n')
    s=region(s,'    if (&sheng_als_attach)', '    gChannel = sheng_adsp_channel(')
    assert not any(v in s for v in ('sheng_als_', 'sheng_fastrpc_', 'sheng_tftp_', 'kSensors','kDomainsAls'))
    assert all(v in s for v in ('avs/audio','kernel/elf_loader','charger/charger','gps/gps_service',
                                'qcom_servloc_answer(', 'sheng_adsp_channel("IPCRTR"'))
    return s

def sensor_glink():
    """Apply the .117 ADSP intent sizes without changing Sheng's shared ABI."""
    s=(shared/'QcomGlink.c').read_text()
    s=once(s,'#include "QcomGlink.h"','#include "QcomGlink.h"\n#include "HesQshIntents.h"')
    s=once(s,'put32(m + 8, c->intent_size);','put32(m + 8, hes_rx_capacity(c,index));')
    s=once(s,'static void progress(QcomGlink *g)', '#include "HesQshRx.inc"\nstatic void progress(QcomGlink *g)')
    s=once(s,'        if (c->up)\n            for (unsigned k',
        '''        if(c->up && hes_qrtr_profile(c->name,c->intent_size,c->intent_count))
            for(unsigned k=0;k<c->intent_count;++k)
                if(c->local[k].busy==2)hes_qrtr_done(g,c,k);
        if (c->up)
            for (unsigned k''')
    s=once(s,'if (avail < 16 + chunk)', 'if (avail < align8(16 + chunk))')
    s=once(s,'    } else {\n        uint32_t fill = cmd',
           '''    } else if(hes_qrtr_profile(c->name,c->intent_size,c->intent_count)){
        hes_qrtr_receive(g,c,index,cmd,chunk,left);
    } else {
        uint32_t fill = cmd''')
    s=once(s,'if (!c->local[k].advertised && !c->local[k].busy) {',
           'if (!c->local[k].advertised && !c->local[k].busy && param2<=hes_rx_capacity(c,k)) {')
    return s

def motion_qrtr():
    """Sensor PD and audio share IPCRTR. Never attach the brightness controller."""
    s=(shared/'ShengQrtr.c').read_text()
    s='#include "HesQshIntents.h"\n'+once(s,'"IPCRTR", 1200, 8,',
        '"IPCRTR", HES_QRTR_LIMIT, HES_QRTR_COUNT,')
    s=region(s,'static const QcomPdDomain kDomains[]','static const QcomPdDomain kDomainsAls[]')
    s=once(s,'kDomainsAls[]','kDomains[]')
    s=region(s,'extern void sheng_als_attach','static QcomQrtr gQrtr;', '''extern int hes_motion_attach(void);
extern void hes_motion_offline(void);
extern void sheng_tftp_attach(void);
extern void sheng_fastrpc_start(void);
''')
    s=region(s,'    const int useAls =','    const uint32_t n = qcom_servloc_answer',
             '    const QcomPdDomain *domains = kDomains;\n'
             '    const unsigned count = (unsigned)(sizeof kDomains / sizeof kDomains[0]);\n')
    s=region(s,'    if (&sheng_als_attach)', '    gChannel = sheng_adsp_channel(','''    (void)hes_motion_attach();
    sheng_tftp_attach();
    sheng_fastrpc_start();
''')
    s=once(s,'        native_qrtr_stats[11]++;','        hes_motion_offline();\n        native_qrtr_stats[11]++;')
    assert 'sheng_als_' not in s and 'msm/adsp/sensor_pd", 74, kSensors' in s
    return s

def build(env,peripherals_only=False):
    dest=env['out']/'daily'
    dest.mkdir(exist_ok=True)
    (dest/'IcelandSmmuBypass.h').write_text(stream_header())
    (dest/'QcomQrtr.h').write_text(once((shared/'QcomQrtr.h').read_text(),
                                       '#define QCOM_QRTR_MAX_LOCAL 12u',
                                       '#define QCOM_QRTR_MAX_LOCAL 16u'))
    (dest/'QcomTftpQrtr.h').write_text((shared/'QcomTftpQrtr.h').read_text())
    include=[dest,here,here.parent/'usb',shared,pkg/'common',wifi,audio,root/'sheng/drivers/Ath12kWifi/include',bt/'include',bt/'src']
    flags=tuple(x for path in include for x in ('-I',str(path)))
    objs=[]
    def obj(src,*,mac=False,bs=False,late=False):
        out=dest/(src.stem+'.o')
        args=flags+(('-DXNU_TARGET_OS_OSX=1',) if mac else ())
        if src.name=='HesBacklight.cpp':
            if os.getenv('HES_DFPS')=='1':args+=('-DHES_DFPS=1',)
            if motion:args+=('-DHES_MOTION_HID=1',)
        if bs:bsd(env,src,out,args)
        else:env['compile_c' if src.suffix=='.c' else 'compile_cpp'](src,out,args)
        if late:
            target=dest/(src.stem+'.late.o')
            env['make_late'](env['objcopy'],out,target,src.name)
            out=target
        objs.append(out)
    def emit(name,body,**kw):
        src=dest/name
        src.write_text(body)
        obj(src,**kw)
    motion=os.getenv('HES_REUSE_M6')=='1' and os.getenv('HES_BALDUR_DESKTOP')=='1'
    for name in ('QcomSmem','QcomGlink','QcomSmp2p','QcomQmp','QcomMdt','ShengGpr','GeniI2c','QcomQrtr'):
        if motion and name=='QcomGlink':emit('QcomGlink.c',sensor_glink())
        elif name=='QcomQrtr':emit('QcomQrtr.c',(shared/'QcomQrtr.c').read_text())
        else:obj(shared/(name+'.c'))
    usb=motion and os.getenv('HES_ROOT_STAGE')=='1'
    if motion:
        emit('ShengQrtr.c',motion_qrtr())
        emit('HesFastRpc.cpp',rpc(dest,True),mac=True)
        emit('ShengTftp.c',(shared/'ShengTftp.c').read_text())
        obj(here/'HesMotion.cpp',mac=True)
        obj(here/'HesRgbPort.c',bs=True)
        from haptics import generate as haptics
        haptics(dest)
        obj(here/'HesHaptics.cpp',mac=True)
        chassis_flags='#define HES_CHASSIS 1\n' if usb else ''
        if os.getenv('HES_VIDEO')=='1':
            chassis_flags+='#define HES_VIDEO 1\n'
        if os.getenv('HES_DFPS')=='1':
            chassis_flags+='#define HES_DFPS 1\n'
        if os.getenv('HES_REUSE_M6')=='1' and os.getenv('HES_FAST_PRESENT')=='1':
            chassis_flags+='#define HES_BT_HW_PROFILE 1\n'
        emit('HesServices.cpp',chassis_flags+'#define HES_IMU 1\n'+(here/'HesServices.cpp').read_text())
    else:
        emit('ShengQrtr.c',manual_qrtr())
        obj(here/'HesServices.cpp')
    import microphone
    if microphone.enabled():
        emit('HesMicHw.cpp',microphone.hardware(),mac=True)
        emit('ShengAudioService.cpp',microphone.service(),mac=True,late=True)
    if microphone.enabled() or not peripherals_only:
        from audio import compose,reach
        emit('ShengAudioReach.c',reach())
        emit('HesAudio.cpp',compose(dest,capture=microphone.enabled()),mac=True)
    from battery import compose as battery_source
    if usb:
        native_usb=runpy.run_path(str(root/'hes/usb/dual_role.py'))
        emit('HesUsbTuning.cpp',native_usb['table']())
        dp_on=os.getenv('HES_DP_ENABLE','0' if os.getenv('HES_PUBLIC_CI')=='1' else '1')=='1'
        if dp_on:
            objs.extend(runpy.run_path(str(root/'hes/dp/build.py'))['build'](env,bsd))
        else:
            emit('HesDpStub.cpp',
                 'extern "C" bool hes_dp_link_update(unsigned,unsigned,bool){return false;}\n'
                 'extern "C" bool hes_dp_link_end(){return true;}\n'
                 'extern "C" unsigned hes_dp_link_stage(unsigned){return 0;}\n'
                 'extern "C" void hes_dp_report(){}\n'
                 'extern "C" void hes_dp_link_history(){}\n'
                 'extern "C" void hes_external_init(void) __asm__("__GLOBAL__sub_I_HesExternalDisplay.cpp");\n'
                 'extern "C" void hes_external_init(void){}\n'
                 'extern "C" void *hes_external_display_allocate(void){return nullptr;}\n'
                 'extern "C" bool hes_live_scanout(void *){return false;}\n',mac=True)
        obj(here.parent/'usb'/'HesWcdSwitch.cpp',mac=True)
        obj(here/'HesRtc.cpp',mac=True)
        obj(here.parent/'usb'/'HesBulkPort.c',bs=True)
        objs.extend(runpy.run_path(str(root/'hes/usb/build_host.py'))['build'](env))
    if usb or not peripherals_only:
        emit('HesBattery.cpp',battery_source(qbg=os.getenv('HES_BALDUR_DESKTOP')=='1',usb=usb),mac=True,late=True)
    if usb or not peripherals_only:
        wcn=power()
        if usb:
            import chassis
            chassis.verify()
            wcn+='\n#define HES_CHASSIS_TEMP 1\n'
            wcn+='\n#include "HesRepeater.inc"\n#include "HesChassis.inc"\n'
        emit('HesWcn.cpp',wcn)
    if peripherals_only:return objs
    emit('HesFirmware.c',firmware(),bs=True)
    emit('HesAdsp.cpp',adsp(usb))
    emit('HesRadio.cpp',radio(dest),mac=True)
    emit('HesNet.cpp',net(),mac=True)
    # The prebuilt XNU version can be much older than this boot image.
    # Only M6 daily builds supply a more recent lower bound before networking.
    if os.getenv('HES_REUSE_M6')=='1':
        stamp=int(time.time())
        if not 1767225600 <= stamp < 4102444800:raise ValueError('invalid HES build clock')
        rtc='#define HES_STOCK_RTC 1\n' if usb else ''
        emit('HesCoreTime.c',rtc+f'#define HES_DAILY_BUILD_UTC {stamp}ULL\n'+
             (here/'HesCoreTime.c').read_text(),bs=True)
    else:
        obj(here/'HesCoreTime.c',bs=True)
    emit('qbt_tty.c',bluetooth_tty(),bs=True)
    import hamilton
    (dest/'HesBtTables.h').write_text(hamilton.tables())
    emit('HesBluetooth.cpp',bluetooth())
    obj(here/'HesBacklight.cpp',mac=True,late=True)
    if not microphone.enabled():obj(shared/'ShengAudioService.cpp',mac=True,late=True)
    ath=sorted((work/'ath').glob('*.o'))
    assert len(ath)==128
    return [*objs,*ath]

def standalone():
    peripherals_only='--peripherals-only' in sys.argv
    tree=next(root.glob('upstream/out/hes/*/*/tree'))
    builder=pkg/'build-iceland-legacy-display.py'
    tmp=work/'compile'
    tmp.mkdir(exist_ok=True)
    sys.argv=[str(builder),'--tree',str(tree),'--device',str(pkg.parent)]
    code=builder.read_text().split('    renames = []')[0]
    code=code.replace('-Wno-unused-but-set-global','-Wno-unused-but-set-variable')
    code=code.replace('res.stdout[-5000:]','res.stdout[-50000:]')
    code=code.replace("out = tree / 'build/native-legacy-display'",'out = tmp')
    code=runpy.run_path(str(root/'hes/package/recipe.py'))['relocate'](code,root,True)
    exec(code+'''    print("Compiled HES daily objects",len(build(dict(globals(),**locals()),peripherals_only)))
main()
''',dict(globals(),__file__=str(builder),tmp=tmp,peripherals_only=peripherals_only))
if __name__=='__main__':standalone()
