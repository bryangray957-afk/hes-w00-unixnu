# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Run the production battery publisher and worker event branch on a host.

IOKit substitutes model property publication and lifetime only. The actual
PowerProto/OCV decoders and unmodified production event code are compiled;
this does not validate the macOS menu or physical charging.
"""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

COMMON = r"""
#pragma once
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <map>
#include <string>
using OSSymbol = char;
struct OSDictionary {
  std::map<std::string,uint64_t> values;
  const uint64_t *getObject(const char *key) const {
    auto i=values.find(key); return i==values.end()?nullptr:&i->second;
  }
  void removeObject(const char *key) { values.erase(key); }
};
struct IOService;
inline IOService *hostPublished;
inline unsigned hostRegisters, hostUpdates;
struct IOService {
  OSDictionary registry; unsigned refs=1;
  virtual ~IOService() = default;
  static IOService *getPlatform() { static IOService platform; return &platform; }
  bool init() { return true; }
  bool attach(IOService *) { ++refs; return true; }
  void release() { if(!--refs) delete this; }
  void setProperty(const char *key,uint64_t value,unsigned=0) { registry.values[key]=value; }
  void removeProperty(const char *key) { registry.removeObject(key); }
  void registerService() { assert(!hostPublished); hostPublished=this; ++hostRegisters; }
};
struct IOPMPowerSource: IOService {
  OSDictionary dictionary; OSDictionary *properties=&dictionary;
  bool settingsChangedSinceUpdate=false;
  // Match IOPMPowerSource's protected member, not the IORegistry key name.
  const OSSymbol *externalConnectedKey="ExternalConnected", *chargingKey="IsCharging";
  const OSSymbol *currentCapacityKey="CurrentCapacity", *voltageKey="Voltage", *amperageKey="Amperage";
  void set(const char *key,uint64_t n) { dictionary.values[key]=n; settingsChangedSinceUpdate=true; }
  void setBatteryInstalled(bool n) { set("BatteryInstalled",n); }
  void setMaxCapacity(uint32_t n) { set("MaxCapacity",n); }
  void setTimeRemaining(uint32_t n) { set("TimeRemaining",n); }
  void setCurrentCapacity(uint32_t n) { set(currentCapacityKey,n); }
  void setVoltage(uint32_t n) { set(voltageKey,n); }
  void setAmperage(int32_t n) { set(amperageKey,(uint64_t)(int64_t)n); }
  void setIsCharging(bool n) { set(chargingKey,n); }
  void setExternalConnected(bool n) { set(externalConnectedKey,n); }
  void updateStatus() {
    for(auto &v:dictionary.values) registry.values[v.first]=v.second;
    settingsChangedSinceUpdate=false; ++hostUpdates;
  }
};
#define OSDeclareDefaultStructors(x)
#define OSDefineMetaClassAndStructors(x,y)
#define OSTypeAlloc(x) new x
"""

HARNESS = r"""
#include "common.h"
#include "HesSoccpGlink.h"
#include "HesBatteryOcv.h"
#include "HesPowerBattery.cpp"
static uint32_t level=3,battOcv=1,battOem=0;
static hes_battery_ocv ocvState;
static hes_battery_format format={100,100,1,HES_NEGATIVE_CHARGES};
static struct { bool thermal_fault; } fan;
static int source=-1;
static uint32_t usbVbusOnline,usbVbusMv,usbVbusMa,usbVbusValid;
static bool soccpMapFailed,initialized=true,usbLinkUp=true;
static int32_t baldur_cpu_temp_dc() { return 350; }
static std::map<std::string,uint32_t> bootArgs;
static bool PE_parse_boot_argn(const char *name,void *value,size_t bytes) {
  assert(bytes==sizeof(uint32_t));
  auto it=bootArgs.find(name);
  if(it==bootArgs.end())return false;
  *static_cast<uint32_t *>(value)=it->second;return true;
}
static void configure() {
/* PRODUCTION_CONFIG */
}
/* PRODUCTION_BATTERY */
static void workerEvent(hes_soccp_result rc,const hes_power_poll &poll,uint64_t now,uint64_t &expiry) {
/* PRODUCTION_WORKER_EVENT */
}
static bool has(const char *key) { return hostPublished && hostPublished->registry.getObject(key); }
static uint64_t value(const char *key) { assert(has(key)); return *hostPublished->registry.getObject(key); }
static hes_power_poll sample() {
  hes_power_poll p={}; p.valid=(1U<<HES_POWER_FIELDS)-1;
  p.raw[HES_BAT_STATUS]=HES_BAT_CHARGING; p.raw[HES_BAT_PRESENT]=1;
  p.raw[HES_BAT_CAPACITY]=9800; p.raw[HES_BAT_VOLTAGE]=4400000;
  p.raw[HES_BAT_CURRENT]=-250; p.raw[HES_BAT_TEMP]=3000;
  p.raw[HES_USB_ONLINE]=1; p.raw[HES_USB_VOLTAGE]=9000000; p.raw[HES_USB_CURRENT]=2000000;
  return p;
}
static void missingMeasurements() {
  assert(!has("CurrentCapacity") && !has("Voltage") && !has("Amperage"));
  assert(!has("IsCharging") && !has("BatteryTemperatureDeciC"));
  assert(value("BatteryDataStale")==1 && value("MaxCapacity")==100);
  assert(value("BatteryInstalled")==1);
}
int main(int argc,char **argv) {
  assert(argc==2); int which=atoi(argv[1]);
  auto p=sample(); uint64_t expiry=0;
  if(which==1) {
    workerEvent(HES_SOCCP_WAIT,p,1000,expiry);
    workerEvent(HES_SOCCP_LOST,p,2000,expiry);
    assert(!hostPublished && !hostRegisters && !expiry);
    return 0;
  }
  workerEvent(HES_SOCCP_SAMPLE,p,1000,expiry);
  assert(value("CurrentCapacity")==98 && value("IsCharging")==1);
  assert(value("ExternalConnected")==1 && value("USBInputVoltageMV")==9000);
  assert(expiry==16000 && source==1 && usbVbusValid);
  IOService *original=hostPublished;
  if(which==17 || which==18){
    format={};battOcv=battOem=0;
    bootArgs["hes-batt-oem"]=bootArgs["hes-batt-ocv"]=1;
    if(which==18){bootArgs["hes-batt-temp-div"]=UINT32_MAX;bootArgs["hes-batt-pol"]=0;}
    configure();
    if(which==17)assert(format.units_per_percent==100 && format.units_per_c==100 &&
                        format.units_per_ma==1 && format.polarity==HES_NEGATIVE_CHARGES);
    else assert(format.units_per_c==UINT32_MAX && format.polarity==HES_CURRENT_UNVERIFIED);
  }
  switch(which) {
  case 2:
    workerEvent(HES_SOCCP_READY,p,15999,expiry);
    assert(value("CurrentCapacity")==98);
    workerEvent(HES_SOCCP_WAIT,p,16000,expiry);
    missingMeasurements();
    assert(!has("ExternalConnected") && !has("USBInputVoltageMV") && !has("USBInputCurrentMA"));
    assert(!expiry && source==-1 && !usbVbusValid);
    break;
  case 3:
    workerEvent(HES_SOCCP_LOST,p,1001,expiry); missingMeasurements();
    assert(!expiry && source==-1 && !usbVbusValid);
    break;
  case 4:
    workerEvent(HES_SOCCP_ERROR,p,1001,expiry); missingMeasurements();
    assert(soccpMapFailed && !initialized && !usbLinkUp && !expiry);
    break;
  case 5:
    p.raw[HES_BAT_CAPACITY]=10100;
    workerEvent(HES_SOCCP_SAMPLE,p,2000,expiry); missingMeasurements();
    assert(value("ExternalConnected")==1 && value("USBInputVoltageMV")==9000);
    assert(source==1 && usbVbusValid && expiry==17000);
    break;
  case 6:
    p.raw[HES_USB_ONLINE]=p.raw[HES_USB_VOLTAGE]=p.raw[HES_USB_CURRENT]=0;
    p.raw[HES_BAT_STATUS]=HES_BAT_DISCHARGING; p.raw[HES_BAT_CURRENT]=250;
    workerEvent(HES_SOCCP_SAMPLE,p,2000,expiry);
    assert(value("CurrentCapacity")==98 && value("IsCharging")==0 && value("ExternalConnected")==0);
    assert(value("USBInputVoltageMV")==0 && source==0 && usbVbusValid);
    break;
  case 7:
    p.valid &= ~(1U<<HES_BAT_VOLTAGE);
    workerEvent(HES_SOCCP_SAMPLE,p,15000,expiry); missingMeasurements();
    assert(expiry==30000); // The independently valid USB observation still expires.
    workerEvent(HES_SOCCP_SAMPLE,p,20000,expiry);
    assert(expiry==35000 && !has("CurrentCapacity"));
    break;
  case 8:
    p.raw[HES_BAT_CAPACITY]=5000; p.raw[HES_BAT_TEMP]=2700;
    workerEvent(HES_SOCCP_SAMPLE,p,2000,expiry);
    assert(value("CurrentCapacity")>90 && ocvState.ema_uv && expiry==17000);
    workerEvent(HES_SOCCP_LOST,p,2001,expiry); missingMeasurements();
    assert(!ocvState.ema_uv && !expiry);
    break;
  case 12:
    p.raw[HES_BAT_CAPACITY]=10100;
    workerEvent(HES_SOCCP_SAMPLE,p,2000,expiry);
    assert(value("ExternalConnected")==1 && !has("CurrentCapacity"));
    workerEvent(HES_SOCCP_WAIT,p,17000,expiry);
    assert(!has("ExternalConnected") && !has("USBInputVoltageMV") && !has("USBInputCurrentMA"));
    assert(!usbVbusValid && source==-1 && !expiry);
    break;
  case 9:
    workerEvent(HES_SOCCP_LOST,p,2000,expiry); missingMeasurements();
    p.raw[HES_BAT_CAPACITY]=9700; workerEvent(HES_SOCCP_SAMPLE,p,3000,expiry);
    assert(value("CurrentCapacity")==97 && value("BatteryDataStale")==0 && expiry==18000);
    assert(value("ExternalConnected")==1 && value("IsCharging")==1);
    break;
  case 10:
    p.raw[HES_BAT_STATUS]=HES_BAT_DISCHARGING; p.raw[HES_BAT_CURRENT]=250;
    p.valid &= ~(1U<<HES_USB_ONLINE);
    workerEvent(HES_SOCCP_SAMPLE,p,2000,expiry);
    assert(value("CurrentCapacity")==98 && expiry==17000);
    assert(!has("ExternalConnected") && !has("USBInputVoltageMV") && !has("USBInputCurrentMA"));
    assert(source==-1 && !usbVbusValid);
    break;
  case 11:
    p.raw[HES_BAT_CAPACITY]=5000; p.raw[HES_BAT_TEMP]=2700;
    workerEvent(HES_SOCCP_SAMPLE,p,2000,expiry); assert(ocvState.ema_uv);
    fan.thermal_fault=true;
    workerEvent(HES_SOCCP_SAMPLE,p,3000,expiry); missingMeasurements();
    assert(!ocvState.ema_uv && expiry==18000);
    break;
  case 13:
  case 14:
  case 15:
  case 16:
  case 17:
  case 18:
    p.raw[HES_BAT_CAPACITY]=5000; p.raw[HES_BAT_TEMP]=2700;
    p.gauge_valid=true; p.gauge={5000,10000,5000};
    if(which==14)p.gauge.full_mah=4000;
    if(which==15)fan.thermal_fault=true;
    workerEvent(HES_SOCCP_SAMPLE,p,2000,expiry);
    if(which==15)missingMeasurements();
    else if(which==14 || which==18)assert(value("CurrentCapacity")>90); // validated OCV fallback
    else {
      assert(value("CurrentCapacity")==50 && value("BatteryTemperatureDeciC")==350);
      assert(!ocvState.ema_uv);
      if(which==16){
        p.gauge_valid=false;
        workerEvent(HES_SOCCP_SAMPLE,p,3000,expiry);
        assert(value("CurrentCapacity")>90 && ocvState.ema_uv);
      }
    }
    break;
  default: assert(false);
  }
  assert(hostPublished==original && hostRegisters==1);
  delete hostPublished; hostPublished=nullptr;
}
"""

@unittest.skipUnless(os.name == 'posix', 'host C/C++ checks require POSIX compilers')
class BatteryPublication(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix='hes-battery-publication-')
        cls.addClassCleanup(cls.temp.cleanup)
        directory = Path(cls.temp.name)
        power = Path(__file__).resolve().parents[1] / 'package/HesPower'
        (directory/'common.h').write_text(COMMON, encoding='utf-8')
        for name in ('IOKit/IOLib.h', 'IOKit/IOPlatformExpert.h', 'IOKit/IOService.h',
                     'IOKit/pwr_mgt/IOPM.h', 'IOKit/pwr_mgt/IOPMPowerSource.h',
                     'libkern/c++/OSDictionary.h', 'libkern/c++/OSSymbol.h'):
            path = directory/name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text('#include "common.h"\n', encoding='utf-8')
        board = (power/'HesPowerBoard.cpp').read_text(encoding='utf-8')
        start = board.index('battery(const hes_power_poll &poll)')
        start = board.rfind('\n', 0, start)+1
        battery = board[start:board.index('void worker(', start)]
        start = board.index('if (rc == HES_SOCCP_SAMPLE)')
        end = board.index('\n\t\t}\n\t\tif (fanLevel', start)
        harness = HARNESS.replace('/* PRODUCTION_BATTERY */', battery)
        harness = harness.replace('/* PRODUCTION_WORKER_EVENT */', board[start:end])
        start = board.index('extern "C" void baldur_platform_ipc_start')
        start = board.index('\tif (level == 3) {', start)
        end = board.index('\n\tthread_t thread', start)
        harness = harness.replace('/* PRODUCTION_CONFIG */', board[start:end])
        (directory/'check.cpp').write_text(harness, encoding='utf-8')
        flags = shlex.split(os.environ.get('HES_BATTERY_TEST_FLAGS', '-fsanitize=address,undefined -fno-omit-frame-pointer'))
        flags += ['-Wall', '-Wextra', '-Werror', '-I'+str(power), '-I'+str(directory)]
        cc = shlex.split(os.environ.get('CC', 'gcc'))
        cxx = shlex.split(os.environ.get('CXX', 'g++'))
        objects = []
        for name in ('HesPowerProto', 'HesBatteryOcv'):
            obj = directory/(name+'.o')
            cls.checked(cc+['-std=c11']+flags+['-c', str(power/(name+'.c')), '-o', str(obj)])
            objects.append(str(obj))
        cls.binary = directory/'battery-publication'
        cls.checked(cxx+['-std=c++17']+flags+[str(directory/'check.cpp')]+objects+['-o', str(cls.binary)])

    @staticmethod
    def checked(command):
        result = subprocess.run(command, capture_output=True, text=True, timeout=30)
        if result.returncode:
            raise AssertionError('Battery publication check failed:\n'+result.stdout+result.stderr)

    def run_case(self, case):
        self.checked([str(self.binary), str(case)])

def battery_case(case):
    def test(self):
        self.run_case(case)
    return test

for number, label in enumerate(('no_fabricated_service', 'expiry_boundary', 'link_lost',
        'corrupt_link', 'invalid_battery_preserves_valid_usb', 'charger_unplug',
        'invalid_samples_cannot_refresh', 'ocv_loss', 'fresh_recovery',
        'invalid_usb_does_not_stale_battery', 'thermal_fault_invalidates_ocv',
        'invalid_battery_does_not_disable_usb_expiry',
        'honor_oem_allows_real_fifty_percent', 'honor_placeholder_falls_back',
        'honor_missing_temperature_does_not_publish', 'honor_not_carried_into_next_sweep',
        'honor_real_boot_defaults', 'honor_explicit_invalid_boot_overrides'), start=1):
    setattr(BatteryPublication, 'test_'+label, battery_case(number))

if __name__ == '__main__':
    unittest.main()
