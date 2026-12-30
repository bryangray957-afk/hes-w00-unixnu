// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOLib.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/pwr_mgt/IOPMPowerSource.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSSymbol.h>
#include "HesPowerProto.h"

void hes_battery_publish(const hes_battery &, const hes_usb_input *);

class HesBattery : public IOPMPowerSource {
	OSDeclareDefaultStructors(HesBattery)

	void forget(const OSSymbol *key)
	{
		if (key && properties->getObject(key)) {
			properties->removeObject(key);
			removeProperty(key);
			settingsChangedSinceUpdate = true;
		}
	}

public:
	void publish(const hes_battery &bat, const hes_usb_input *usb, bool first)
	{
		if (first) {
			setBatteryInstalled(true);
			setMaxCapacity(100);
			setTimeRemaining(0xffff); // unknown
		}
		setCurrentCapacity(bat.percent);
		setVoltage(bat.voltage_mv);
		setAmperage(bat.net_ma);
		setIsCharging(bat.status == HES_BAT_CHARGING);
		setProperty("BatteryTemperatureDeciC", static_cast<uint32_t>(bat.temp_deci_c), 32);
		if (usb) {
			setExternalConnected(usb->online);
			setProperty("USBInputVoltageMV", usb->voltage_mv, 32);
			setProperty("USBInputCurrentMA", usb->input_ma, 32);
		} else {
			forget(externalConnectedKey);
			removeProperty("USBInputVoltageMV");
			removeProperty("USBInputCurrentMA");
		}
		updateStatus();
		if (first)
			registerService();
	}
};

OSDefineMetaClassAndStructors(HesBattery, IOPMPowerSource)

// Only the SOCCP worker calls this, after hes_power_read_battery succeeds.
void hes_battery_publish(const hes_battery &bat, const hes_usb_input *usb)
{
	static HesBattery *service;
	const bool first = !service;
	if (first) {
		IOService *platform = IOService::getPlatform();
		if (!platform)
			return;
		HesBattery *battery = OSTypeAlloc(HesBattery);
		if (!battery)
			return;
		if (!battery->init() || !battery->attach(platform)) {
			battery->release();
			return;
		}
		service = battery;
		battery->release(); // Permanent platform attachment retains the service.
	}
	service->publish(bat, usb, first);
}
