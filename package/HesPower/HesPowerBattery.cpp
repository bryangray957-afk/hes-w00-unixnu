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
void hes_battery_invalidate(const hes_usb_input *);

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

	void updateUsb(const hes_usb_input *usb)
	{
		if (usb) {
			setExternalConnected(usb->online);
			setProperty("USBInputVoltageMV", usb->voltage_mv, 32);
			setProperty("USBInputCurrentMA", usb->input_ma, 32);
		} else {
			forget(externalConnectedKey);
			removeProperty("USBInputVoltageMV");
			removeProperty("USBInputCurrentMA");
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
		updateUsb(usb);
		setProperty("BatteryDataStale", false);
		updateStatus();
		if (first)
			registerService();
	}

	void invalidate(const hes_usb_input *usb)
	{
		// The installed pack and fixed percentage scale remain known. Drop
		// expired measurements, rather than displaying a frozen percentage
		// or fabricating 0%. USB validity is independent of battery data.
		forget(currentCapacityKey);
		forget(voltageKey);
		forget(amperageKey);
		forget(isChargingKey);
		removeProperty("BatteryTemperatureDeciC");
		updateUsb(usb);
		setProperty("BatteryDataStale", true);
		updateStatus();
	}
};

OSDefineMetaClassAndStructors(HesBattery, IOPMPowerSource)

namespace {
HesBattery *service; // Only the SOCCP worker publishes or invalidates.
}

// Only the SOCCP worker calls this, after validating a gauge or OCV sample.
void hes_battery_publish(const hes_battery &bat, const hes_usb_input *usb)
{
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

void hes_battery_invalidate(const hes_usb_input *usb)
{
	// No service is created until the first independently valid sample.
	if (service)
		service->invalidate(usb);
}
