// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define HES_HONOR_QBG 1
#define HES_FAST_CHARGE 1
#include "../daily/HesBattery.h"

using namespace hes::battery;

static Sample make_safe_usb_sample(int32_t voltage_uv = 4150000, int32_t temp_tenth_c = 280,
                                   int32_t usb = 1, int32_t usb_uv = 9000000, int32_t usb_ua = 4000000) {
    Sample s{};
    auto put = [&](Field f, int32_t v) {
        s.value[f] = v;
        s.mask |= 1u << f;
    };
    put(Status, usb ? 1 : 2);
    put(Present, 1);
    put(Capacity, 6200);
    put(Usb, usb);
    put(UsbEnd, usb);
    put(Voltage, voltage_uv);
    put(Temp, temp_tenth_c);
    put(Current, 3500000);
    put(UsbVoltage, usb_uv);
    put(UsbCurrent, usb_ua);
    put(Design, 10000000);
    put(Full, 9980000);
    return s;
}

int main() {
    // 1. OemSetU32 wire format matches Honor .117 GLINK (532 B)
    OemSetU32 pkt(0x11cu, 1u);
    static_assert(sizeof(pkt) == 532);
    uint32_t w[5]{};
    memcpy(w, &pkt, sizeof w);
    assert(w[0] == 0x800eu && w[1] == 1u && w[2] == 0x10001u && w[3] == 0x11cu && w[4] == 1u);
    uint32_t used = 0;
    memcpy(&used, reinterpret_cast<const uint8_t *>(&pkt) + 528, 4);
    assert(used == 4u);

    // 2. Direct-charge telemetry query & response parsing
    Packet q{};
    assert(oemGetQuery(scStateID, q) == 20u);
    assert(q.owner == 0x800eu && q.op == 0x10000u && q.a == 0x30au && q.b == 4u);
    Sample s = make_safe_usb_sample();
    uint32_t resp[133] = { 0x800eu, 1u, 0x10000u, 0x30au, 2u };
    resp[132] = 4u;
    assert(s.telemetryResponse(scStateID, reinterpret_cast<const uint8_t *>(resp), sizeof resp));
    assert(s.haveScState && s.scState == 2u);
    resp[3] = 0x314u; resp[4] = 5u;
    assert(s.telemetryResponse(adapterTypeID, reinterpret_cast<const uint8_t *>(resp), sizeof resp));
    assert(s.haveAdapterType && s.adapterType == 5u);
    // Wrong size ignored cleanly
    resp[132] = 8u;
    assert(s.telemetryResponse(scStateID, reinterpret_cast<const uint8_t *>(resp), sizeof resp) == false);

    // 3. Adapter wattage calculation
    assert(adapterWatts(make_safe_usb_sample(4150000, 280, 1, 9000000, 4000000)) == 36u);
    assert(adapterWatts(make_safe_usb_sample(4150000, 280, 1, 11000000, 6000000)) == 66u);
    assert(adapterWatts(make_safe_usb_sample(4150000, 280, 1, 20000000, 10000000)) == 150u); // clamped
    assert(adapterWatts(make_safe_usb_sample(4150000, 280, 0, 9000000, 4000000)) == 0u);

    // 4. Safety gates
    assert(FastCharge::safe(make_safe_usb_sample(4150000, 280, 1)));
    assert(!FastCharge::safe(make_safe_usb_sample(4150000, 280, 0)));    // unplugged
    assert(!FastCharge::safe(make_safe_usb_sample(3200000, 280, 1)));    // too low voltage
    assert(!FastCharge::safe(make_safe_usb_sample(4600000, 280, 1)));    // too high voltage
    assert(!FastCharge::safe(make_safe_usb_sample(4150000, -10, 1)));    // too cold (<0 C)
    assert(!FastCharge::safe(make_safe_usb_sample(4150000, 460, 1)));    // too hot (>45 C)

    // 5. Full 3-step handshake (0x101 -> 0x11c -> 0x300)
    FastCharge fc{};
    uint64_t now = 1000;
    uint32_t expected_props[3] = { 0x101u, 0x11cu, 0x300u };
    for (unsigned i = 0; i < 3; ++i) {
        fc.observe(s, now);
        assert(fc.sending && fc.inFlightProp == expected_props[i]);
        auto out = fc.packet();
        assert(out.property == expected_props[i] && out.value == 1u);
        fc.sent(now);
        assert(fc.pending && !fc.sending);
        uint32_t ack[4] = { 0x800eu, 1u, 0x10001u, 0u };
        assert(fc.receive(reinterpret_cast<const uint8_t *>(ack), sizeof ack));
        assert(!fc.pending && (fc.ackMask & (1u << i)));
        now += 100;
    }
    assert(fc.complete() && fc.ackMask == 0x7u && fc.errMask == 0u);
    fc.observe(s, now);
    assert(!fc.sending && !fc.pending);

    // 6. Detach resets cleanly for next plug-in
    Sample unplugged = make_safe_usb_sample(4150000, 280, 0);
    fc.observe(unplugged, now);
    assert(!fc.complete() && fc.ackMask == 0u && fc.errMask == 0u);

    // 7. Timeout & error do not retry same cable session
    fc.observe(s, now);
    fc.sent(now);
    assert(!fc.timeout(now + 499));
    assert(fc.timeout(now + 500));
    assert(fc.errMask == 0x1u && fc.ackMask == 0u && fc.index == 1u);
    fc.observe(s, now + 600);
    assert(fc.inFlightProp == 0x11cu);
    fc.sent(now + 600);
    uint32_t nack[4] = { 0x800eu, 1u, 0x10001u, 1u };
    assert(fc.receive(reinterpret_cast<const uint8_t *>(nack), sizeof nack));
    assert(fc.errMask == 0x3u && fc.index == 2u);

    // 8. Disabled boot-arg blocks all writes
    FastCharge off{};
    off.enabled = false;
    off.observe(s, now);
    assert(!off.sending && !off.pending && off.index == 0u);

    // 9. GLINK disconnect resets cleanly
    fc.disconnect();
    assert(fc.index == 0u && fc.ackMask == 0u && fc.errMask == 0u && !fc.pending);

    puts("HES fast-charge: OemSetU32/telemetry/watts/safety/3-step/timeout/reset OK");
    return 0;
}
