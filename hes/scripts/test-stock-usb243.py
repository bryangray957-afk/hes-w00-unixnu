"""Compare HES register fields with the local HES-W00 EFI USB drivers.

Run from the project root with /usr/bin/python3. All non-stack MMIO is
synthetic. Only replay the listed USB setup blocks of the pinned images.
"""
import hashlib
import struct
import subprocess
import tempfile
import uuid
from pathlib import Path

from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE
from unicorn import arm64_const as arm

inputs = Path("private/boot-input")
volume = (inputs/"volume1.fv").read_bytes()
def driver(guid, sha):
    blob = (inputs/"modules"/(guid+".efi")).read_bytes()
    assert hashlib.sha256(blob).hexdigest() == sha and blob in volume
    return blob

cfg = driver("cd823a4d-7dec-4531-ae5d-4134fa4127b8",
             "a658c0326ad94256fb4b3f4649076354b356b12ac8224be68fd1b11f73ae02a6")
fn = driver("94f8a6a7-dc34-4101-88c1-99179cceae83",
            "9cbd205a22a7f939db1c11afb5bdcab3299b03e237f95ca821d392338b3e081a")
exit_group = uuid.UUID("27abf055-b1b8-4c26-8048-748f37baa2df").bytes_le
assert cfg[0x14028:0x14038] == fn[0x16038:0x16048] == exit_group
assert cfg[0xf266:].startswith("EnableHighSpeedOnlyForPri\0".encode("utf-16le"))
def calls(data, links):
    for pc,dest in links.items():
        opcode, = struct.unpack_from("<I",data,pc)
        assert opcode == (0x94000000 | (((dest-pc)//4)&0x3ffffff)),hex(pc)
calls(cfg,{0x6a80:0x61e0,0x6a84:0x6364,0x6428:0xa058,0x6bbc:0x643c,0x64e4:0xa30c,
           0x1c38:0x4c3c,0x4cb0:0x7434,0x4cb8:0x76a4})
calls(fn,{0x616c:0x3858,0x388c:0x87e4,0x38c4:0xa7ec,0x1c6c:0x5fd8,0x6010:0x6124,
          0x61b4:0x4ac4,0x4d10:0xa7ec})
print("HES USB EFI hashes, volume, HS policy name, call sites and exit event groups verified")

with tempfile.TemporaryDirectory() as tmp:
    exe = str(Path(tmp)/"stock")
    subprocess.run(["xcrun","clang++","-std=c++17","-Wall","-Werror",
                    "hes/usb/test-stock243.cpp","-o",exe],check=True)
    tables = {}
    for line in subprocess.check_output([exe,"--sequence"],text=True).splitlines():
        name,*values = line.split()
        tables.setdefault(name,[]).append(tuple(int(v,16) for v in values))

image,stack,context,services,stall,usb = 0x100000,0x200000,0x202000,0x203000,0x204000,0xa600000
def replay(blob,initial,mode):
    u = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    u.mem_map(image,0x20000)
    u.mem_write(image,blob)
    u.mem_map(stack,0x6000)
    u.mem_write(context+0x1f0,struct.pack("<Q",usb))
    u.mem_write(services+0xf8,struct.pack("<Q",stall))
    u.mem_write(image+(0x15718 if blob is cfg else 0x16500),struct.pack("<Q",services))
    u.reg_write(arm.UC_ARM64_REG_SP,stack+0x1800)
    u.reg_write(arm.UC_ARM64_REG_X19,context)
    u.reg_write(arm.UC_ARM64_REG_X27,usb)
    u.reg_write(arm.UC_ARM64_REG_X21,usb if blob is cfg else usb+0xc704)
    u.reg_write(arm.UC_ARM64_REG_X22,0xf8808)
    u.reg_write(arm.UC_ARM64_REG_X23,image+0x15000)
    regs,trace,waits = {},[],[]
    read,write = (0x83ec,0x8460) if blob is cfg else (0xbe64,0xbed8)
    def callback(cpu,addr,size,_):
        x0 = cpu.reg_read(arm.UC_ARM64_REG_X0)
        off = x0-usb
        if addr==stall:
            waits.append((len(trace),x0))
        elif addr==image+0x643c:
            assert mode!="force"
            cpu.reg_write(arm.UC_ARM64_REG_X0,int(mode=="fallback"))
        elif addr==image+read:
            assert 0<=off<0x100000
            cpu.reg_write(arm.UC_ARM64_REG_W0,regs.get(off,initial))
        elif addr==image+write:
            assert 0<=off<0x100000
            regs[off]=cpu.reg_read(arm.UC_ARM64_REG_W1)
            trace.append((off,regs[off]))
        else:
            raise AssertionError(hex(addr))
        cpu.reg_write(arm.UC_ARM64_REG_PC,cpu.reg_read(arm.UC_ARM64_REG_LR))
    for target in (image+read,image+write,stall,image+0x643c):
        u.hook_add(UC_HOOK_CODE,callback,begin=target,end=target)
    def block(start,end):
        u.emu_start(image+start,image+end,count=5000)
        assert u.reg_read(arm.UC_ARM64_REG_PC)==image+end
    if blob is cfg:
        u.mem_write(image+0x157b8,bytes([int(mode=="force")]))
        block(0x6a88,0x6ba0)
        u.reg_write(arm.UC_ARM64_REG_X8,usb)
        block(0x664c,0x665c)
        names=["ss" if mode=="success" else "hs","common"]
        assert waits==([] if mode=="success" else [(1,100),(4,100)])
    else:
        block(0x38cc,0x39c8)
        block(0x3ba4,0x3c14)
        names=["post"]
    model,expected={},[]
    for name in names:
        for offset,mask,value in tables[name]:
            model[offset]=(model.get(offset,initial)&~mask)|value
            expected.append((offset,model[offset]))
    assert trace==expected,(mode,trace,expected)

for seed in (0,0xffffffff,0x55555555,0xaaaaaaaa,0x102004):
    for path in ("force","fallback","success"):
        replay(cfg,seed,path)
    replay(fn,seed,"reset_ok")
print("HES 20 EFI replays matched the C++ tables, including write order, masks and both 100 us stalls")

# USB TCSR votes, observed through an isolated synthetic page.
u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
u.mem_map(image,0x20000)
u.mem_write(image,cfg)
u.mem_map(0x1fd5000,0x1000)
u.reg_write(arm.UC_ARM64_REG_X0,0)
u.reg_write(arm.UC_ARM64_REG_X1,1)
u.mem_write(0x1fd5044,bytes([0x5a])*28)
u.emu_start(image+0xa498,image+0xa4c8,count=16)
values=struct.unpack("<7I",u.mem_read(0x1fd5044,28))
assert values==tuple(0x5a5a5a5a+int(i in (2,6)) for i in range(7))
print("HES EFI reference clock enable touched USB3 and USB2 bit 0 only")
