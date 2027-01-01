#pragma once
#include <stdint.h>

extern "C" uint64_t hes_usb_fb_challenge(const uint8_t *, uint8_t *, uint8_t *);
extern "C" bool hes_usb_fb_valid(uint64_t, const uint8_t *, const uint8_t *);
extern "C" void hes_usb_fb_restart(uint64_t);

namespace hesusb {
// Private, fixed-size vendor IN requests. SETUP carries four bytes per
// fragment. Only a completed, authenticated 0x79 status can dispatch.
struct Fastboot {
    uint8_t expected[32]{}, received[32]{};
    uint64_t deadline = 0;
    unsigned next = 0;
    bool inFlight = false, committed = false;

    void reset() { *this = {}; }

    void finish(bool ok) {
        if (!inFlight) return;
        inFlight = false;
        if (!ok) { reset(); return; }
        if (!committed) return;
        auto expires = deadline;
        reset();
        hes_usb_fb_restart(expires);
    }

    void exchange(const uint8_t *s, uint8_t *out, const uint8_t *key) {
        unsigned op = s[1];
        bool magic = s[2]=='H' && s[3]=='F' && s[4]=='B' && s[5]=='1';
        out[0]='H'; out[1]='F'; out[2]='B'; out[3]='1'; out[4]=uint8_t(op);
        if (op == 0x70 && magic) {
            reset();
            deadline = hes_usb_fb_challenge(key, out+8, expected);
            if (deadline) { inFlight=true; next=0x71; return; }
        } else if (deadline && !committed && op == next) {
            if (op >= 0x71 && op <= 0x78) {
                for (unsigned i=0; i<4; ++i) received[4*(op-0x71)+i] = s[2+i];
                inFlight = true;
                ++next;
                return;
            }
            if (op == 0x79 && magic && hes_usb_fb_valid(deadline, expected, received)) {
                inFlight = committed = true;
                return;
            }
        }
        reset();
        out[5]=1;
    }
};
}
