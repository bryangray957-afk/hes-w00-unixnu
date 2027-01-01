"""Exercise the exact generated HES transport with Sheng's host fixtures."""
from pathlib import Path
import os,runpy,sys
tmp=Path(sys.argv[1])
os.environ.setdefault('HES_DAILY_WORK',str(tmp))
build=runpy.run_path('hes/daily/build.py')
from net_port import ethernet,section,once,sheng

src=build['net']()
eth=ethernet((build['pkg']/'ShengEthernet.cpp').read_text())
assert 'ifnet_stat_increment_in(gIf, count, bytes, 0)' in src
assert 'if (gRxPendingPackets >= 128)' in src and 'mbuf_allocpacket_list(64,' in src
assert 'on_link_update, on_rx_packet_ex' in src and 'bpf_tap_in(' in src
assert 'on_scan_cache_updated' in section(src,'const struct nw_wifi_events gEvents','};')
assert 'getChecksumSupport(' in eth and 'kChecksumFamilyTCPIP' in eth
assert 'kChecksumTCPIPv6' in eth and 'kChecksumUDPIPv6' in eth
assert eth.index('publishMediumDictionary(media)') < eth.index('setSelectedMedium(medium)') < eth.index('interface->registerService();')
test=(sheng/'tests/wifi_tx_host.cpp').read_text()
tx=section(src,'int mbuf_read(', 'void if_event_stub(')
out=section(eth,'    UInt32 outputPacket(', '    void link(')
test=once(test,'#include "../WifiNet.cpp"','static bool gRxProfile;\n'+tx)
test=once(test,'#include "../ShengEthernet.cpp"',out)
(tmp/'wifi-tx.cpp').write_text(test)
(tmp/'wifi-rx.inc').write_text(section(src,'void apply_rx_csum(', 'void on_rx_packet_ex('))
(tmp/'wifi-power.inc').write_text(section(src,'const bool wasOn=gPower,next=', 'return 0; }'))

# Replay the generated station ioctl and user-client paths with fake events.
# Association parsing and radio credentials remain in the separate join tests.
ui = (section(src,'#define SIOCSA80211', 'extern "C" int sheng_kev_post')+
      section(src,'struct apple80211req {','ifnet_t gIf;')+
      section(src,'template<class T> struct WifiSetting {', 'uint32_t gRxFrames,')+
      section(src,'WifiSetting<int> gAssocResult', 'void log(int level, const char *fmt, ...) __attribute__')+
      section(src,'struct UiCounter {','// What the address configuration exchanges,')+
      section(src,'void fill_channel(', '// Inspect the held scan cache')+
      section(src,'int apple80211(bool set, apple80211req &rq) {','    case kAssociate: {')+
      section(src,'    case kDisassociate: case kDeauth:', '  case SIOCGIFMEDIA: {')+
      ' default: return EOPNOTSUPP;} }\n'+
      section(src,'  int (*const kernelRequest)(', '  bool attached = false;')+
      section(src,'extern "C" void iceland_wifi_menu_uc_opened(void) {','extern "C" void sheng_wifi_net_start('))
ui+='\n#define SHENG_SIOCSA80211 SIOCSA80211\n#define SHENG_SIOCGA80211 SIOCGA80211\n'
ui+='auto gWifiKernelRequest=kernelRequest;\nstruct Client {bool administrator=false;\n'
ui+=section(eth,'    enum { kInputSize = 0x3c30','};')+'};\n'
ui+=section(eth,'    IOReturn request(IOExternalMethodArguments *args) {','    IOReturn externalMethod(')+'};\n'
(tmp/'wifi-ui.inc').write_text(ui)
