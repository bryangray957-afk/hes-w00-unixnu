// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <random>
#include "../daily/HesMotion.h"
#include "../daily/HesRgbWire.h"
#include "qsh-payload.h"

using namespace hes::motion;

int main() {
    // 1. Port mapping must not overlap RGB ports (0x4012..0x4014)
    static_assert(portOf(Accel) == 0x4010u);
    static_assert(portOf(Gyro) == 0x4011u);
    static_assert(portOf(Mag) == 0x4015u);
    static_assert(portOf(Mag) < hes::rgb::port || portOf(Mag) > hes::rgb::port + 2u);
    static_assert(kindOfPort(0x4010u) == Accel);
    static_assert(kindOfPort(0x4011u) == Gyro);
    static_assert(kindOfPort(0x4015u) == Mag);
    static_assert(kindOfPort(0x4012u) == Count);
    static_assert(kindOfPort(0x4013u) == Count);
    static_assert(kindOfPort(0x4014u) == Count);
    assert(strcmp(name(Mag), "mag") == 0);

    // 2. axis(Mag, ...) matches binary32 microtesla -> milli-uT (exponent -3)
    auto check_mag = [](float ut, int32_t want) {
        uint32_t bits = 0;
        memcpy(&bits, &ut, sizeof bits);
        int32_t got = 0;
        assert(axis(Mag, bits, got));
        assert(abs(got - want) <= 1);
    };
    check_mag(0.0f, 0);
    check_mag(50.0f, 50000);
    check_mag(-50.0f, -50000);
    check_mag(42.125f, 42125);
    int32_t bad = 0;
    assert(!axis(Mag, 0x7fc00000u, bad)); // NaN
    assert(!axis(Mag, 0x7f800000u, bad)); // +Inf
    assert(!axis(Mag, 0xff800000u, bad)); // -Inf
    float over = 12000.0f;
    uint32_t over_bits = 0;
    memcpy(&over_bits, &over, sizeof over_bits);
    assert(!axis(Mag, over_bits, bad));   // > 10,000 uT

    std::mt19937 rng(0x5600);
    for (unsigned i = 0; i < 20000; ++i) {
        uint32_t bits = rng();
        float f = 0.0f;
        memcpy(&f, &bits, sizeof f);
        int32_t n = 0;
        const bool ok = axis(Mag, bits, n);
        const double expected = double(f) * 1000.0;
        if (!std::isfinite(expected) || fabs(expected) > 10000001.0) {
            assert(!ok);
        } else if (fabs(expected) < 9999999.0) {
            assert(ok && fabs(expected - n) <= 0.51);
        }
    }

    // 3. QSH "mag" SUID discovery + vector decode
    uint8_t wire[384]{};
    QshSuid magSuid{0x22222222222ULL, 0x999999999999ULL};
    Payload lookupPb, namePb;
    namePb.id(2, magSuid);
    qshpb_put_bytes(&namePb.w, 1, reinterpret_cast<const uint8_t *>("mag"), 3);
    lookupPb.id(1, lookup);
    lookupPb.event(768, namePb);
    size_t len = lookupPb.ind(wire);
    Message found{};
    assert(decode(Mag, wire, len, found) && same(magSuid, found.found));
    assert(!decode(Accel, wire, len, found) && !decode(Gyro, wire, len, found));

    Payload p, vec;
    p.id(1, magSuid);
    float xyz[3] = { 12.5f, -34.25f, 48.0f };
    qshpb_put_bytes(&vec.w, 1, reinterpret_cast<const uint8_t *>(xyz), sizeof xyz);
    p.event(1025, vec);
    len = p.ind(wire);
    Message report{};
    assert(decode(Mag, wire, len, report) && report.ready && same(report.src, magSuid));
    assert(report.sample.v[0] == 12500 && report.sample.v[1] == -34250 && report.sample.v[2] == 48000);

    // 4. Channel lifecycle: lookup -> discover -> probe -> dark stop -> wake rearm
    Group g{};
    assert(g.link(1, 20, 1, true));
    Action a = g.ch[Mag].step(100, false);
    assert(a.op == Op::Lookup && a.txn != 0);
    assert(g.rx(Mag, 1, 20, found, 110));
    assert(same(g.ch[Mag].id, magSuid));
    a = g.ch[Mag].step(120, false);
    assert(a.op == Op::Start && a.us == 50000);
    assert(g.rx(Mag, 1, 20, report, 150));
    Sample out{};
    assert(g.ch[Mag].take(false, out) && out.v[2] == 48000);
    g.ch[Mag].delivered(true, 160);
    // Dark mode stops active stream
    g.ch[Mag].change(20000);
    assert(g.ch[Mag].step(200, false).op == Op::Stop);
    Message stopAck{};
    stopAck.response = g.ch[Mag].waiting;
    assert(g.rx(Mag, 1, 20, stopAck, 210));
    assert(g.ch[Mag].active == 0);
    assert(g.ch[Mag].step(215, false).op == Op::Start && g.ch[Mag].active == 20000);
    assert(g.ch[Mag].step(220, true).op == Op::Stop);
    stopAck.response = g.ch[Mag].waiting;
    assert(g.rx(Mag, 1, 20, stopAck, 230));
    assert(g.ch[Mag].active == 0);
    // Wake rearms discovery if blocked
    g.ch[Mag].defer(300);
    assert(g.ch[Mag].blocked && g.ch[Mag].rearm(310, false, true));

    // 5. Encode "mag" lookup packet succeeds
    uint8_t pkt[192]{};
    assert(encode(Mag, Op::Lookup, {}, 0, 1, pkt, sizeof pkt) > 0);

    puts("HES compass (mag): ports/axis/20k-fuzz/QSH-decode/lifecycle OK");
    return 0;
}
