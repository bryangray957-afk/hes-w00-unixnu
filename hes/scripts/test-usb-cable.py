# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Offline USB cable regression. All identities except HES VID/PID are synthetic."""
from copy import deepcopy
from pathlib import Path
import json, runpy
from unittest.mock import patch
import hes_cable as c

def node(name, cls='', kids=(), **kw):
    return dict(IORegistryEntryName=name, IOObjectClass=cls, IORegistryEntryChildren=list(kids), **kw)

def socket(number, loc, cable):
    parent = dict(ParentPortNumber=number, ParentPortType=2)
    m = {'Vendor ID':0x1234,'Product ID':7,'bcdDevice':1,'VDO Count':4,'Product Type':3,
         'VDOs':[v.to_bytes(4,'little') for v in (0x18001234,0,0x70001,cable)]}
    sop = node("SOP'",'IOPortTransportComponentCCUSBPDSOPp', Metadata=m, **parent,
               **{'Product Type':3,'Specification Revision':3})
    cc = node('CC',kids=[node("SOP"),sop],Active=True,**parent)
    usb = node('USB2',Active=True,Tunneled=False,PortDataRoleDescription='Host',
               **parent,**{'Vendor ID':0x1209,'Product ID':1})
    p = node('Port-USB-C',kids=(cc,usb),IORegistryEntryLocation=str(number),
             PortNumber=number,ConnectionActive=True)
    return node('AppleHPMDeviceHALType3',kids=[p],IORegistryEntryLocation=loc), sop, usb

target = node('IOUSBHostDevice','IOUSBHostDevice',idVendor=0x1209,idProduct=1,
              IORegistryEntryID=123,locationID=1,UsbLinkSpeed=480000000)
path = 'IOService:/test/AppleHPMDeviceHALType3@C/Port-USB-C@1'
port = node('hs','AppleUSB20XHCIARMPort',[target],UsbIOPort=path,UsbTransportState=path+'/USB2',locationID=1)
root = node('controller',kids=[port])
one,sop,transport = socket(1,'C',0x61082040)
two,other,_ = socket(2,'D',0x33082842)
assert c.passive_speed(sop) == 0 and c.passive_speed(other) == 2
assert c.identify(port,[two,one]) == (1,0)
assert c.identify(port,[two]) is None and c.identify(port,[one,one]) is None
assert c.identify(dict(port,UsbTransportState=path+'/USB3'),[one]) is None
assert c.direct([root],123) == (port,target) and c.direct([root],124)==(None,None)
assert c.direct([node('root',kids=[dict(port,IORegistryEntryChildren=[node('hub',kids=[target])])])])==(None,None)
for bad in (0,0x61082047,0x61082044):
    obj=deepcopy(sop)
    obj['Metadata']['VDOs'][3]=bad.to_bytes(4,'little')
    assert c.passive_speed(obj) is None
for field, val in [('Vendor ID',1),('Product ID',2),('bcdDevice',3),('VDO Count',5),
                   ('Product Type',4),('VDOs',[b'\0']*4)]:
    assert c.passive_speed(dict(sop,Metadata={**sop['Metadata'],field:val})) is None
assert c.passive_speed(dict(sop,IORegistryEntryName='SOP')) is None
with patch.object(c,'registry',side_effect=[[root],[two,one],[root]]):
    assert c.observe(123)==(480000000,(1,0))
with patch.object(c,'registry',side_effect=[[root],[two,one],[]]):
    assert c.observe(123)==(None,None)
transport['Product ID']=8
assert c.identify(port,[one]) is None
summary=runpy.run_path(str(Path(__file__).with_name('boot-events.py')))['summarize']
parse=runpy.run_path(str(Path(__file__).with_name('daily-report.py')))['parse']
def record(e,port,code,rate=480000000):
    return json.dumps(dict(seconds=e,devices=[[0x1209,1,e]],details=[dict(
        link_bps=rate,interfaces=[[0,255,0,0]],cable_port=port,cable_code=code)]))
out=parse(summary([record(1,1,0),record(2,2,2),record(3,1,True),record(4,2,2,10000000000)]))
assert out['1'].mac_cable==(1,0) and out['2'].mac_cable==(2,2) and out['3'].mac_cable is None
assert out['1'].mac_link==out['2'].mac_link==('480 Mb/s','present')
assert out['4'].mac_link==('10 Gb/s','present')
assert any('USB2-only' in s for s in out['1'].report())
print('USB HPM passive cable & actual link kept separate, wrong port, hub and swap rejected')
