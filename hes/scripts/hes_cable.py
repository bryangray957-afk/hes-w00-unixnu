# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Read a directly attached HES cable marker from macOS without opening USB."""
import plistlib
import re
import subprocess
from xml.parsers.expat import ExpatError

HES = (0x1209, 1)
RATES = {12_000_000: '12 Mb/s', 480_000_000: '480 Mb/s',
         5_000_000_000: '5 Gb/s', 10_000_000_000: '10 Gb/s'}
# USB PD passive Cable VDO bits 2:0. See include/linux/usb/pd_vdo.h.
# Values describe signaling, not measured bandwidth or confirmed continuity.
CABLE = {0: 'USB 2 only', 1: 'USB 3 Gen 1', 2: 'USB 3 Gen 2', 3: 'USB4 Gen 3'}


def passive_speed(sop):
    """Decode only an unambiguous PD 3.x passive cable identity, never SOP."""
    m = sop.get('Metadata')
    if (sop.get('IOObjectClass') != 'IOPortTransportComponentCCUSBPDSOPp' or
            sop.get('IORegistryEntryName') != "SOP'" or
            sop.get('Specification Revision') != 3 or sop.get('Product Type') != 3 or
            not isinstance(m, dict) or m.get('Product Type') != 3 or m.get('VDO Count') != 4):
        return None
    words = m.get('VDOs')
    if not isinstance(words, list) or len(words) != 4 or any(
            not isinstance(w, bytes) or len(w) != 4 for w in words):
        return None
    identity, _, product, cable = [int.from_bytes(w, 'little') for w in words]
    # Match HPM's independent fields before trusting the byte order. Do not
    # retain or print cable/partner identifiers, certificates or device serials.
    if ((identity >> 27) & 7 != 3 or not identity & 0xffff or
            identity & 0xffff != m.get('Vendor ID') or product >> 16 != m.get('Product ID') or
            product & 0xffff != m.get('bcdDevice') or not cable or (cable & 7) not in CABLE):
        return None
    return cable & 7


def children(obj):
    rows = obj.get('IORegistryEntryChildren')
    return [r for r in rows if isinstance(r, dict)] if isinstance(rows, list) else []


def direct(roots, entry=None):
    """Match the actual direct XHCI child. A hub's marker says nothing about its downstream cable."""
    matches = []
    for root in roots:
        for port in children(root):
            if port.get('IOObjectClass') not in ('AppleUSB20XHCIARMPort', 'AppleUSB30XHCIARMPort'):
                continue
            for dev in children(port):
                if (dev.get('IOObjectClass') != 'IOUSBHostDevice' or
                        (dev.get('idVendor'), dev.get('idProduct')) != HES or
                        (entry is not None and entry != dev.get('IORegistryEntryID')) or
                        not dev.get('locationID') or port.get('locationID') != dev.get('locationID')):
                    continue
                matches.append((port, dev))
    return matches[0] if len(matches) == 1 else (None, None)


def identify(port, roots):
    if not port:
        return None
    path = port.get('UsbIOPort')
    if not isinstance(path, str):
        return None
    match = re.search(r'/AppleHPMDeviceHALType3@([0-9a-fA-F]+)/Port-USB-C@([0-9]+)$', path)
    if not match:
        return None
    controller, number = match.groups()
    index = int(number)
    usb = 'USB2' if port['IOObjectClass'] == 'AppleUSB20XHCIARMPort' else 'USB3'
    if not index or port.get('UsbTransportState') != path + '/' + usb:
        return None
    sockets = [p for r in roots if r.get('IORegistryEntryLocation') == controller
               for p in children(r) if p.get('IORegistryEntryName') == 'Port-USB-C' and
               p.get('IORegistryEntryLocation') == number and p.get('PortNumber') == index]
    if len(sockets) != 1 or sockets[0].get('ConnectionActive') is not True:
        return None
    sub = [s for s in children(sockets[0]) if s.get('ParentPortNumber') == index and
           s.get('ParentPortType') == 2 and s.get('Active') is True]
    # Do not reuse CC information across detach or a change of partner.
    links = [s for s in sub if s.get('IORegistryEntryName') == usb and
             s.get('PortDataRoleDescription') == 'Host' and s.get('Tunneled') is False and
             (s.get('Vendor ID'), s.get('Product ID')) == HES]
    cc = [s for s in sub if s.get('IORegistryEntryName') == 'CC']
    if len(links) != 1 or len(cc) != 1:
        return None
    markers = [s for s in children(cc[0]) if s.get('IORegistryEntryName') == "SOP'" and
               s.get('ParentPortNumber') == index and s.get('ParentPortType') == 2]
    code = passive_speed(markers[0]) if len(markers) == 1 else None
    return (index, code) if code is not None else None


def registry(cls):
    raw = subprocess.check_output(['ioreg', '-a', '-l', '-r', '-c', cls],
                                  stderr=subprocess.DEVNULL, timeout=2)
    nodes = plistlib.loads(raw)
    return [r for r in nodes if isinstance(r, dict)] if isinstance(nodes, list) else []


def observe(entry=None):
    try:
        port, dev = direct(registry('AppleUSBXHCI'), entry)
        if dev is None:
            return None, None
        rate = dev.get('UsbLinkSpeed')
        marker = identify(port, registry('AppleHPMDeviceHALType3'))
        if marker is not None:
            # A cable swap between the two snapshots invalidates the match.
            eid = dev.get('IORegistryEntryID')
            _, check = direct(registry('AppleUSBXHCI'), eid)
            if not eid or not check or check.get('UsbLinkSpeed') != rate:
                return None, None
        return rate if type(rate) is int and rate in RATES else None, marker
    except (plistlib.InvalidFileException, ExpatError, subprocess.SubprocessError, OSError, ValueError):
        return None, None


if __name__ == '__main__':
    rate, marker = observe()
    print('平板当前 USB 速率', RATES.get(rate, '未识别到唯一的直连平板'))
    if marker is None:
        print('线缆能力未知，不能由当前速率推断。')
    else:
        port, code = marker
        print(f'Mac 的 USB-C {port} 号口，线缆标记为 {CABLE[code]}。')
        if code == 0 and rate == 480_000_000:
            print('这条线仅声明 USB 2 数据能力，当前连接无法验证 USB 3。')
