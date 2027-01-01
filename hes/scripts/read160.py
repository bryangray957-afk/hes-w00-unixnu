"""Read one HES report via EP0. Requires PyUSB and libusb for hardware."""
import argparse
import json
import time
from read154 import decode


def read(device):
    cfg = device.get_active_configuration()
    if cfg.bConfigurationValue != 1 or cfg.bNumInterfaces != 1:
        raise ValueError("unexpected configuration")
    iface = cfg[0, 0]
    if (iface.bInterfaceClass, iface.bInterfaceSubClass, iface.bInterfaceProtocol,
            iface.bNumEndpoints) != (255, 0, 0, 0):
        raise ValueError("unexpected diagnostic interface")
    return decode(bytes(device.ctrl_transfer(0xc0, 0x5a, 0x4845, 0, 96, timeout=500)))


def wait(core, vid, pid, seconds):
    deadline = time.monotonic() + seconds
    reason = "no matching device"
    while time.monotonic() < deadline:
        try:
            found = list(core.find(find_all=True, idVendor=vid, idProduct=pid))
            if len(found) > 1:
                raise RuntimeError("ambiguous USB target")
            if found:
                return read(found[0])
        except (core.USBError, ValueError) as error:
            reason = str(error)
        time.sleep(0.1)
    raise TimeoutError(reason)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("vid", "pid"):
        parser.add_argument(name, type=lambda value: int(value, 16))
    parser.add_argument("--seconds", type=int, default=100)
    args = parser.parse_args()
    import usb.core
    print(json.dumps(wait(usb.core, args.vid, args.pid, args.seconds)))
