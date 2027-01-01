import subprocess
import tempfile
from pathlib import Path
from read160 import wait


class Device:
    bConfigurationValue = bNumInterfaces = 1
    bInterfaceClass = 255
    bInterfaceSubClass = bInterfaceProtocol = bNumEndpoints = 0
    USBError = OSError
    attempts = 0

    def find(self, **kwargs):
        assert kwargs == dict(find_all=True, idVendor=0x1234, idProduct=0x5678)
        return [self]

    def get_active_configuration(self):
        return self

    def __getitem__(self, key):
        assert key == (0, 0)
        return self

    def ctrl_transfer(self, *args, timeout):
        assert args == (0xc0, 0x5a, 0x4845, 0, 96) and timeout == 500
        self.attempts += 1
        if self.attempts == 1:
            raise OSError("disconnect")
        if self.attempts == 2:
            return self.raw[:-1]
        if self.attempts == 3:
            return self.raw[:12] + b"F" + self.raw[13:]
        return self.raw


with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "control"
    subprocess.run(["clang++", "-std=c++17", "-Wall", "-Werror", "hes/ufs/test-control160.cpp",
                    "-o", exe], check=True)
    d = Device()
    d.raw = subprocess.check_output([exe, "emit"])
    result = wait(d, 0x1234, 0x5678, 3)
    assert d.attempts == 4 and result["ttbr_roundtrip"] and result["page_audit_ok"]
    assert result["rows"]["C"] == ["00088888", "00000000"]
    import json
    print(json.dumps(result))
