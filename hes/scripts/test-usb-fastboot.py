"""Loop the real host bridge into the EP0 state machine with a throwaway key.
No hardware I/O, credentials, reboot, or subprocess access to Fastboot.
"""
from pathlib import Path
import contextlib
import io
import runpy
import subprocess
import tempfile

from hes_fb_key import pairing

here = Path(__file__).resolve().parent
client = runpy.run_path(str(here / "usb-fastboot.py"))
test = r'''
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/usb/IOUSBLib.h>
#include <CommonCrypto/CommonHMAC.h>
#include <cassert>
#include <cstring>
#include <cstdio>
#define HES_USB_FASTBOOT 1
static const unsigned char hes_usb_fb_key[32] = {7};
#include "ep161.h"
#include "usb-fastboot-stream.h"
static hesusb::Control160 ctrl;
static hesusb::Ep161 ep;
static int dispatch, step, counter;
extern "C" uint64_t hes_usb_fb_challenge(const uint8_t *key, uint8_t *r, uint8_t *expect) {
    uint8_t msg[40]="HES-FB1D";
    memset(r,++counter,32);
    memcpy(msg+8,r,32);
    CCHmac(kCCHmacAlgSHA256,key,32,msg,40,r+32);
    msg[7]='H';
    CCHmac(kCCHmacAlgSHA256,key,32,msg,40,expect);
    return 1;
}
extern "C" bool hes_usb_fb_valid(uint64_t d, const uint8_t *expect, const uint8_t *tag) {
    return d==1 && !memcmp(expect,tag,32);
}
extern "C" void hes_usb_fb_restart(uint64_t d) { assert(d==1); ++dispatch; }
static IOReturn transfer(void *,IOUSBDevRequestTO *r) {
    assert(r->bmRequestType==0xc0 && r->wLength==96 && r->bRequest==0x70+step);
    uint8_t s[]={0xc0,r->bRequest,uint8_t(r->wValue),uint8_t(r->wValue>>8),
                 uint8_t(r->wIndex),uint8_t(r->wIndex>>8),96,0};
    ep.begin(ctrl,s,8,0x1209,1,nullptr);
    assert(ep.phase==ep.dataIn && !ep.response().bytes[5] && ep.response().size==96);
    memcpy(r->pData,ep.response().bytes,96);
    r->wLenDone=96;
    bool done=false;
    assert(ep.finish(ctrl,true,96,done) && !done && !dispatch);
    assert(ep.finish(ctrl,false,0,done) && !done);
    ++step;
    assert(dispatch==int(step==10));
    return 0;
}
static bool tx(unsigned op, const uint8_t *part=nullptr, bool cancel=false) {
    uint8_t s[]={0xc0,uint8_t(op),'H','F','B','1',96,0};
    if(part)memcpy(s+2,part,4);
    ep.begin(ctrl,s,8,0x1209,1,nullptr);
    if(ep.phase!=ep.dataIn)return false;
    bool done=false, ok=!ep.response().bytes[5];
    assert(ep.finish(ctrl,true,96,done) && !done);
    if(cancel)ep.cancel(ctrl);
    else assert(ep.finish(ctrl,false,0,done) && !done);
    return ok;
}
int main(int argc,char **argv) {
    assert(argc==3);
    assert(!tx(0x70));
    ctrl.address=1; ctrl.config=1;
    assert(!tx(0x79));
    assert(tx(0x70) && !tx(0x72) && !tx(0x71));
    assert(tx(0x70) && tx(0x71,nullptr,true) && !tx(0x72));
    uint8_t old[32]={};
    for(unsigned i=0; i<5; ++i) {
        assert(tx(0x70));
        uint8_t tag[32]; memcpy(tag,ctrl.fastboot.expected,32);
        if(i==0) tag[31]^=1;
        if(i==2) memcpy(old,tag,32);
        if(i==3) memcpy(tag,old,32);
        for(unsigned j=0;j<8;++j) assert(tx(0x71+j,tag+4*j));
        if(i==1) ctrl.fastboot.deadline=2;
        if(i==4) { ctrl.reset(); ctrl.address=1; ctrl.config=1; }
        assert(tx(0x79,nullptr,i==2)==(i==2));
        assert(!dispatch && !tx(0x79));
    }
    IOUSBDeviceInterface500 mock={},*p=&mock;
    mock.DeviceRequestTO=transfer;
    int rc=fastboot_exchange(&p);
    assert(!rc && (step==1 || step==10));
    assert(!tx(0x79) && dispatch==int(step==10));
    return dispatch==(*argv[1]=='1')?0:6;
}
'''
with tempfile.TemporaryDirectory() as d:
    tmp = Path(d)
    key_path = tmp / 'pair'
    assert pairing(True, key_path) == pairing(False, key_path)
    key_path.chmod(0o644)
    try:
        pairing(False, key_path)
    except ValueError:
        pass
    else:
        raise AssertionError("world-readable key accepted")
    src = tmp / "device.cpp"
    src.write_text(test)
    exe = tmp / "device"
    subprocess.run(["xcrun", "clang++", "-std=c++17", "-I", here.parent / "usb", "-I", here,
                    src, "-o", exe, "-framework", "IOKit", "-framework", "CoreFoundation"], check=True)
    with contextlib.redirect_stdout(io.StringIO()):
        for reboot in (False, True):
            client["transaction"](exe, int(reboot), 99, bytes([7])+bytes(31), reboot)
        try:
            client["transaction"](exe, 0, 99, bytes(32), True)
        except ValueError:
            pass
        else:
            raise AssertionError("wrong pairing accepted")
print("HES USB Fastboot proof, probe, fragment order, reset, cancellation and one-shot dispatch OK")
