  case kCurrentNetwork: {
    if(st.state<NW_STA_ASSOC || st.state>NW_STA_UP || st.ssid_len>sizeof st.ssid ||
       (st.bssid[0]&1u) || !(st.bssid[0]|st.bssid[1]|st.bssid[2]|st.bssid[3]|st.bssid[4]|st.bssid[5]))
        return ENOENT;
    nw_bss_info b{};
    bool found=false;
    for(int i=0,n=nw_wifi_bss_count();i<n;++i){
      if(!nw_wifi_bss_get(i,&b) && !memcmp(b.bssid,st.bssid,6) && b.ssid_len<=sizeof b.ssid &&
         (!st.ssid_len || !b.ssid_len || (st.ssid_len==b.ssid_len && !memcmp(b.ssid,st.ssid,st.ssid_len)))){
        found=true;break;
      }
    }
    // A targeted survey can replace the cache without including the AP.
    // Only the authorized, live station may supply a missing record. Never
    // synthesize capabilities, IEs or an extra row in the survey.
    if(!found){
      if(st.state!=NW_STA_UP || !st.ssid_len)return ENOENT;
      const uint16_t *freqs=nullptr;
      const size_t n=sheng_wifi_supported_frequencies(&freqs);
      size_t i=0;
      while(i<n && freqs[i]!=st.freq_mhz)++i;
      if(i==n)return ENOENT;
      b={};
      memcpy(b.bssid,st.bssid,6);
    }
    if(st.ssid_len){
        b.ssid_len=st.ssid_len;
        memset(b.ssid,0,sizeof b.ssid);
        memcpy(b.ssid,st.ssid,st.ssid_len);
    }
    if(st.freq_mhz)b.freq_mhz=st.freq_mhz;
    b.signal_dbm=st.signal_dbm;
    if(st.state==NW_STA_UP)b.age_ms=0;
    fill_result(out.res,b,rq.req_len);
    fill_channel(out.res.ch,b.freq_mhz,st.bw_code);
    out.res.snr=st.signal_dbm > -95 && st.signal_dbm < 0 ? st.signal_dbm+95 : 0;
    return copy_out(rq,&out.res,sizeof out.res);
  }
