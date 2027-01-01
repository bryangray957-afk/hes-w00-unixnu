"""Compare the verified YLP patch with HES wiring. No register access."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys

src = Path(sys.argv[1]) if len(sys.argv)>1 else Path.home()/"Downloads/YLP-W00-181cf-ufs-source"
dt = Path(sys.argv[2]) if len(sys.argv)>2 else Path("private/live.dtb")
def read(name, digest):
    data=(src/name).read_bytes()
    if hashlib.sha256(data).hexdigest()!=digest:
        raise ValueError("unexpected 181cf source " + name)
    return data.decode()

patch=read("181cf-from-v7.4-rc6.patch","6ae1a0cb915cd2d32ee7f3dfd87f951673310403bd2b249a27bb989e799f655b")
cfg=read("reference/181cf.config","a150455d162f7ae63582fa43d2dd2bb85b45af2932377d627cb13514baaf1223")
def prop(node,key,fmt="s"):
    return subprocess.check_output(["fdtget","-t"+fmt,str(dt),node,key],text=True).strip()
def keys(node):
    return subprocess.check_output(["fdtget","-p",str(dt),node],text=True).split()
def symbol(name):
    return prop("/__symbols__",name)
def resolve(handle):
    for key in keys("/__symbols__"):
        if "repeater" in key or "phy" in key and ("usb" in key or "qmp" in key):
            path=symbol(key)
            if "phandle" in keys(path) and prop(path,"phandle","x")==handle:
                return path
    raise ValueError("unresolved phandle "+handle)

usb=symbol("dwc3_0")
phy=resolve(prop(usb,"usb-phy","x").split()[0])
rep=resolve(prop(phy,"usb-repeater","x"))
def describe(path):
    status=prop(path,"status") if "status" in keys(path) else "unspecified"
    if status not in ("okay","ok","unspecified"):
        raise ValueError("inactive node "+path)
    return dict(path=path,compatible=prop(path,"compatible"),status=status)
block=patch.split("+&usb {",1)[1].split("+};",1)[0]
def cells(node,key):
    return [int(x,16) for x in prop(node,key,"x").split()]
def require(node,key,expected):
    if cells(node,key)!=expected:
        raise ValueError(f"HES wiring changed {node} {key}")
def handle(name):
    return cells(symbol(name),"phandle")[0]
rails={}
for node,key,label in ((phy,"vdd","L4F"),(phy,"vdda12","L1D"),(phy,"vdd_refgen","L3D"),
                       (rep,"vdd18","L15B"),(rep,"vdd3","L5B")):
    require(node,key+"-supply",[handle(label)])
    rails[key]=dict(rail=label,name=prop(symbol(label),"regulator-name"))
require(phy,"clocks",[handle("rpmhcc"),27,handle("tcsrcc"),2])
require(phy,"resets",[handle("gcc"),21])
require(rep,"reg",[0xfd00])
wrapper=usb.rsplit("/",1)[0]
if cells(wrapper,"reg")[:4]!=[0,0xa600000,0,0x100000] or cells(phy,"reg")[:4]!=[0,0x88e3000,0,0x29c]:
    raise ValueError("unexpected HES wrapper or PHY aperture")
print(json.dumps(dict(
    ylp=dict(board=[line[1:].strip() for line in block.splitlines() if line.startswith("+")],
             gadget=[line for line in cfg.splitlines() if line.startswith(("CONFIG_USB_CONFIGFS","CONFIG_USB_DWC3")) and line.endswith("=y")]),
    hes=dict(controller=describe(usb),mode=prop(usb,"dr_mode"),maximum=prop(usb,"maximum-speed"),
             role_switch="usb-role-switch" in keys(usb),phy=describe(phy),repeater=describe(rep),
             rails=rails,clock_names=prop(phy,"clock-names"),reset_name=prop(phy,"reset-names"),runtime_verified=False)),indent=2))
