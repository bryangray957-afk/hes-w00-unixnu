// SPDX-License-Identifier: BSD-2-Clause-Patent
// Exercise the real periodic gate, including an idle marker after a
// simulated lost USB batch. No operating system registry is accessed.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
using std::string;
static std::vector<string> logLines;
static uint32_t native_bt_stats[16],hes_bt_live[7],hes_bt_frame_stats[6],hes_bt_health[55];
static uint32_t hes_bt_recovery[6],hes_bt_board[3],hes_bt_tty_stats[7],hes_bt_services[3];
struct OSString {
    string value;
    bool isEqualTo(const char *s) const{return value==s;}
    void release(){}
};
#define OSDynamicCast(type,value) static_cast<type *>(value)
struct IOService {
    std::map<string,OSString> values;
    static IOService *getPlatform(){static IOService io;return &io;}
    OSString *copyProperty(const char *s){
        auto i=values.find(s);
        return i==values.end()?nullptr:&i->second;
    }
    void setProperty(const char *s,const char *v){values[s].value=v;}
};
static void hes_record(const char *s){logLines.emplace_back(s);}
static void note(const char *,unsigned,unsigned,unsigned){}
#include "bt-snapshot.inc"
static unsigned count(const char *s){
    unsigned hits=0;
    for(const auto &line:logLines)if(!line.compare(0,string(s).size(),s))++hits;
    return hits;
}
int main(){
    for(unsigned i=0;i<60;++i)btSnapshot(i);
    for(const auto *key:{"BTFOCUS ","BTHCI ","BTSCAN ","BTADDR ","BTDELIVERY ","BTHID ","BTCLASSIC "})
        assert(count((string("MARK DAILY ")+key).c_str())==2);
    auto &v=IOService::getPlatform()->values;
    assert(v["HESBtFocus"].value=="0 0 0 0 0 0");
    logLines.clear();
    hes_bt_health[49]=2;
    hes_bt_health[50]=hes_bt_health[51]=1;
    hes_bt_health[53]=3;hes_bt_health[54]=4;
    btSnapshot(60);
    assert(count("MARK DAILY BTFOCUS 2 1 1 0 3 4")==1);
    assert(v["HESBtFocus"].value=="2 1 1 0 3 4");
    logLines.clear(); // discard the change burst
    for(unsigned i=61;i<=90;++i)btSnapshot(i);
    assert(count("MARK DAILY BTFOCUS 2 1 1 0 3 4")==1);
    hes_bt_health[45]=2;hes_bt_health[46]=480;hes_bt_health[47]=48;
    btSnapshot(93);
    hes_bt_health[46]=96;
    btSnapshot(96);
    assert(v["HESBtInput"].value=="0 0 0 0 0 0 2 96 48 0");
    assert(count("MARK DAILY BTHID 0 0 0 0 0 0 2 96 48 0")==1);
    puts("Hamilton runtime snapshots: foreground, link events, idle repeats and interval changes OK");
}
