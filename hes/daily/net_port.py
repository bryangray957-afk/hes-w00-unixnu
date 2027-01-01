"""Use Sheng's ath12k data path with the existing HES/Iceland en0 and join policy."""
from pathlib import Path

here=Path(__file__).resolve().parent
sheng=here.parents[1]/'sheng/package'

def section(src,begin,end):
    if src.count(begin)!=1:
        raise ValueError('network source changed at '+begin)
    start=src.index(begin)
    return src[start:src.index(end,start+len(begin))]

def once(src,old,new):
    if src.count(old)!=1:
        raise ValueError('network source changed at '+old[:60])
    return src.replace(old,new)

def ethernet(src):
    ref=(sheng/'ShengEthernet.cpp').read_text()
    # Publish the selected 802.11 medium as well as the list. The family
    # answers SIOCGIFMEDIA from IOSelectedMedium even before association.
    # Preserve the boot clock interface if firmware rejects the selection.
    src=once(src,'    if (!ok || !medium) return false;', '''    if (!ok || !medium) return false;
    if (!setSelectedMedium(medium)) hes_record("MARK DAILY MEDIUM 0");
    else hes_record("MARK DAILY MEDIUM 1");''')
    # Distinguish scalar GETs from four-byte buffers such as CONNECTION_ID.
    src=once(src,section(src,"            // The request's own length field", '            if ((set || code =='),
             section(ref,"            // The request's own length field", '            if ((set || code =='))
    support=section(ref,'    IOReturn getChecksumSupport(','    IOReturn enable(IONetworkInterface')
    support=once(support,'isAwdl || ','') # HES only publishes en0.
    support=once(support,section(support,'        uint32_t hwCsum =','        // WCN7850'),'')
    start='    IOReturn enable(IONetworkInterface *) override {'
    # The HES controller, like Sheng, has no IOOutputQueue. Returning
    # kIOReturnOutputDropped (1) would turn ENOBUFS into BSD EPERM.
    if 'createOutputQueue(' in src:
        raise ValueError('review en0 errno handling for the new queue')
    output=section(ref,'    // IONetworkController::createOutputQueue()', '#ifndef SHENG_WIFI_TX_HOST_TEST\n    uint64_t linkSpeedBps')
    output=once(output,section(output,'#ifndef SHENG_WIFI_TX_HOST_TEST','#endif\n        if (output)')+'#endif\n',
                '        int (*output)(mbuf_t) = gWifiOutput;\n')
    src=once(src,section(src,'    // To the WiFi module\'s queue once', '    void link('),output)
    return once(src,start,support+start)

def transport(src):
    ref=(sheng/'WifiNet.cpp').read_text()
    rx=section(ref,'void flush_rx()', 'void note_packet(')
    rx=rx.replace('at most 15','at most 63')
    src=once(src,section(src,'void flush_rx()', 'void note_packet('),rx)
    callbacks=section(ref,'void apply_rx_csum(', '// ---- the interface ----')
    src=once(src,section(src,'void on_rx_packet(', '// ---- the interface ----'),callbacks)
    src=once(src,'bool gRxProfile;', 'bool gRxProfile;\nconstexpr bool gHwCsum=true;')
    tx=section(ref,'errno_t wifi_tx_errno(', '#ifndef SHENG_WIFI_TX_HOST_TEST')
    src=once(src,section(src,'errno_t if_output(', 'void if_event_stub('),tx)
    # Do not walk traffic a second time when tracing is off. BPF still
    # gets the unstripped frames for DHCP and gateway reachability checks.
    src=once(src,'  note_frame(frame, held, false);','  if(gRxProfile)note_frame(frame, held, false);')
    src=once(src,'    if (mbuf_len(m) >= length) note_frame','    if (gRxProfile && mbuf_len(m) >= length) note_frame')
    src=once(src,'    else note_packet(m, length, mbuf_read, true);','    else if(gRxProfile)note_packet(m, length, mbuf_read, true);')
    pre='extern "C" void native_wifi_logf('
    src=once(src,pre,'''#include "HesTraffic.h"
extern "C" {
void hes_record(const char *);
unsigned hes_net_rate[5]={};
}
'''+pre)
    src=once(src,'    if (diagnostics && second % 10 == 0) {',
             (here/'HesTraffic.inc').read_text()+'\n    if (diagnostics && second % 10 == 0) {')
    src=once(src,'check_input(); if (second % 30 == 0) log_traffic();',
             'check_input(); if (diagnostics && second % 30 == 0) log_traffic();')
    return src

def control(src):
    """Apply Sheng's 26C5035r station ABI to the generated HES copy only."""
    ref=(sheng/'WifiNet.cpp').read_text()
    def replace(old,new):
        nonlocal src
        src=once(src,old,new)
    def port(begin,end):
        replace(section(src,begin,end),section(ref,begin,end))

    replace('unsigned gScanCursor, gScanning;','unsigned gScanning;')
    replace('#include "WifiScan.h"','#include "WifiScan.h"\n#include "WifiLink.h"\n#include <sys/proc.h>')
    if 'kEvScanCacheUpdated = 15' not in ref or 'void on_scan_done(int success)' not in ref:
        raise ValueError('expected Sheng 26C5035r scan events and Ath12k success ABI')
    replace('kEvScanDone = 10,','kEvScanDone = 10, kEvScanCacheUpdated = 15,')
    replace('if (code != kEvScanDone || error)',
            'if ((code != kEvScanDone && code != kEvScanCacheUpdated) || error)')
    replace('kRadioInfo = 54,','kRadioInfo = 54, kMcs = 57, kRssiBounds = 106, kNss = 353,')
    replace('kAbortScan = 382,','kAbortScan = 382, kDeviceTypeInDhcpAllow = 552, kProtocolCleanupComplete = 560, kConnectionId = 563,')
    replace(section(src,'// 24A446 _dispatchAsyncAssocEvent','using channel ='),
            section(ref,'// 26C5035r apple80211_join_status','using channel ='))
    replace('void post_event(', (here/'HesWifiUi.inc').read_text()+'\nvoid post_event(')
    replace('const int error = sheng_kev_post(&msg);',
            'const int error = sheng_kev_post(&msg);\n  if(error)hesUi.eventsFailed.add();')
    replace('  gLinkUpMs = up ? continuous_ms() : 0;',
            '  __atomic_store_n(&gLinkUpMs,up?continuous_ms():0,__ATOMIC_RELEASE);')
    replace('void post_link_down(bool involuntary, int reason) {',
            'bool reset_scan_policy();\nvoid post_link_down(bool involuntary, int reason) {\n  const bool cancelled=reset_scan_policy();')
    port('  link_event ev{}; ev.down = 1;', 'void disconnect_user()')
    replace('}\nvoid post_association_result() {',
            '  if(cancelled)post_event(kEvScanDone,nullptr,0);\n}\nvoid post_association_result() {')
    replace(section(src,'    post_event(kEvSsidChanged, nullptr, 0);','    nw_wifi_status st; nw_wifi_status_get(&st);'),
            section(ref,'    bssid_changed_event bev{}; bev.reason = kBssidChangeLinkUpJoin;', '    nw_wifi_status st; nw_wifi_status_get(&st);'))
    replace('  post_link(result == NW_RES_OK);','''  if(result==NW_RES_OK)hesUi.connected();
  post_link(result == NW_RES_OK);
  if(result==NW_RES_OK && bootJoin && hesUi.opens.get())hesUi.askRefresh();''')
    # The worker clears its visible state before its pending disconnect
    # actually drains. Wait on both as Sheng does before switching networks.
    replace(section(src,'int drain_disconnect()', '// ---- what the module tells us ----'),
            section(ref,'int wait_teardown()', '// ---- what the module tells us ----'))
    replace('if (current.state >= NW_STA_AUTH) {','if (current.state >= NW_STA_AUTH || nw_wifi_teardown_pending()) {')
    replace('  __atomic_store_n(&gAnnounceAvailable, 1u, __ATOMIC_RELEASE);',
            '  hesUi.opens.add();\n  hesUi.askRefresh();\n  __atomic_store_n(&gAnnounceAvailable, 1u, __ATOMIC_RELEASE);')
    # The caller can open en0 after the boot association. Deliver current
    # link events from the existing worker, never under a client request.
    replace('    post_driver_available(gPower);\n  }\n  nw_wifi_status st; visible_status(st);',
            '''    post_driver_available(gPower);
    if(gPower && !gLinkSuppressed && __atomic_load_n(&gLinkUpMs,__ATOMIC_ACQUIRE))
        __atomic_store_n(&hesUi.refreshLink,hesUi.id(),__ATOMIC_RELEASE);
  }
  nw_wifi_status st; visible_status(st);''')
    replace('    int e = apple80211(cmd == SIOCSA80211, *rq);',
            '    int e = apple80211(cmd == SIOCSA80211, *rq);\n    hesUi.request(ifp==kKernelRequest,rq->req_type,e,rq->req_len);')
    replace('    static HesTraffic rate;', '    refresh_link_events();\n    refresh_idle_scan(st);\n    hesUi.snapshot(second);\n    static HesTraffic rate;')
    # UniXNU-baldur d8b36024, wuji_wifi_net.cpp. Report a pending cached
    # survey even when the station is idle. Abort must release a waiter.
    replace('  case kState: return answer_value(rq, static_cast<uint32_t>(gPower ? map_state(st.state) : 0));',
            '''  case kState: {
    uint32_t value=gPower?map_state(st.state):0;
    if(gPower && !value && __atomic_load_n(&gScanning,__ATOMIC_ACQUIRE))value=1;
    return answer_value(rq,value); }''')
    replace('w[2] = gPower ? 1 : 0; return copy_out(rq, w, 24);',
            'w[2] = gPower && st.state!=NW_STA_OFF ? 1 : 0; return copy_out(rq, w, 24);')
    replace(section(src,'    case kAbortScan: return 0;', '\n'),
            '''    case kAbortScan:
      if(reset_scan_policy())post_event(kEvScanDone,nullptr,0);
      return 0;''')
    replace('    case kScanCacheClear: case kLocale:', '''    case kProtocolCleanupComplete: {
      // Acknowledge a completed cleanup. Never tear down a newer link.
      uint32_t id=0;
      if(rq.req_len && (rq.req_len!=sizeof id || !rq.req_data))return EINVAL;
      if(rq.req_len && copy_in(rq,&id,sizeof id))return EFAULT;
      return 0; }
    // Baldur treats cache maintenance separately from abort. Do not
    // strand a waiting Apple80211 client by discarding its completion.
    case kScanCacheClear: return 0;
    case kLocale:''')
    # Preserve Iceland's populated channel table, with the 26C5035r version.
    replace('    out.info.count =', '    w[0] = 1;\n    out.info.count =')
    port('void fill_channel(', '// The time the network was heard')
    port('  case kPhyMode: w[0]', '  case kRssi: case kNoise:')
    port('  case kRate: return answer_value(', '  case kTxPower:')
    # BaldurWireless station GETs. HES uses the same nw_wifi_status ABI.
    replace('  case kRssi: case kNoise:', '''  case kNss: return answer_value(rq,st.state==NW_STA_UP?st.nss:0u);
  case kRssiBounds: {
    const int32_t bounds[4]={1,-100,-20,-80};
    return copy_out(rq,bounds,sizeof bounds); }
  case kRssi: case kNoise:''')
    replace('"WCN7860"', '"WCN7850"')
    extra=section(ref,'  case kDeviceTypeInDhcpAllow:', '  default: return EOPNOTSUPP;')
    replace('  case kCurrentNetwork: {',extra.replace('gConnectionId','hesUi.id()')+'  case kCurrentNetwork: {')
    replace(section(src,'  case kCurrentNetwork: {','  default: return EOPNOTSUPP;'),
            (here/'HesWifiCurrent.inc').read_text()+'\n')
    replace('    case kPower: { uint32_t in[6];', '    case kPower: { if(rq.req_len<12)return EINVAL; uint32_t in[6];')
    replace('b.ie, b.ie_len, b.age_ms, now, requestBytes',
            'b.ie, b.ie_len<=sizeof b.ie?b.ie_len:0, b.age_ms, now, requestBytes')
    replace(section(src,'void on_scan_done()','void on_connect_done('),(here/'HesWifiScan.inc').read_text()+'\n')
    replace('  memcpy(gMac, mac, 6);','  memcpy(gMac, mac, 6);\n  gCachedScan=thread_call_allocate(cached_scan_done,nullptr);')
    replace('  gAir = {};','  reset_scan_policy();')
    replace('  gIf = sheng_ethernet_ifnet();\n  nw_wifi_set_events(&gEvents);',
            '  gIf = sheng_ethernet_ifnet();\n  nw_wifi_set_events(&gEvents);\n  post_driver_available(gPower);')
    replace('      if (type == kScanReq) {','      if (type == kScanReq) {\n        if(rq.req_len<0x38u)return EINVAL;')
    replace(section(src,'      { static unsigned said; if (said++ < 16) log(6, "wifi-net: scan request:', '    case kAssociate: {'),
            '''      if(ssidLength>32)return EINVAL;
      int rc=request_scan(st,scanType,ssid,ssidLength,mhz,frequencies,false,rq.req_kernel!=0);
      if(!rc && scanType==kScanTypeCached && st.state==NW_STA_IDLE)hesUi.askRefresh();
      return rc; }
''')
    replace(section(src,'    // A held network that has not been heard','  case kDeviceTypeInDhcpAllow:'),'''    if(!gPower)return ENETDOWN;
    if(!rq.req_data || !rq.req_len)return EINVAL;
    nw_bss_info b{};
    const int rc=next_bss(rq.req_kernel!=0,b);
    if(rc)return rc;
    fill_result(out.res,b,rq.req_len);
    return copy_out(rq,&out.res,sizeof out.res); }
''')
    # Scalar settings cross the ioctl, scan timer and radio callback threads.
    replace('bool gPower = true;',"""template<class T> struct WifiSetting {
    T value;
    operator T()const{return __atomic_load_n(&value,__ATOMIC_ACQUIRE);}
    WifiSetting &operator=(T v){__atomic_store_n(&value,v,__ATOMIC_RELEASE);return *this;}
};
WifiSetting<bool> gPower{true};""")
    for name in ('gLinkSuppressed','gKeyed','gAssocModern'):
        replace('bool '+name+';', 'WifiSetting<bool> '+name+'{};')
    replace('int gAssocResult = kAssocPending;', 'WifiSetting<int> gAssocResult{kAssocPending};')
    replace('gAssocResult, current.signal_dbm','int(gAssocResult), current.signal_dbm')
    replace('unsigned gResultsShown;\n','')
    return src
