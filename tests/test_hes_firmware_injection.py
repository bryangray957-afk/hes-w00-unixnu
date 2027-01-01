# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Exercise the real local injector with synthetic addon/firmware contents."""
from contextlib import redirect_stdout, redirect_stderr
import importlib.util
import io
from pathlib import Path
import struct
import tempfile
import unittest
import zlib

ROOT=Path(__file__).resolve().parents[1]
SPEC=importlib.util.spec_from_file_location('hes_firmware_injector',ROOT/'scripts/inject-baldur-firmware.py')
INJECT=importlib.util.module_from_spec(SPEC);SPEC.loader.exec_module(INJECT)

def addon(entries):
    body=bytearray()
    for name,mode,raw in entries:
        name=name.encode()+bytes([0]);packed=zlib.compress(raw)
        body+=struct.pack('<IIQQ',len(name),mode,len(raw),len(packed))
        body+=name+bytes(-len(name)%8)+packed+bytes(-len(packed)%8)
    return b'NGPUADD2'+struct.pack('<IIQ',len(entries),0,24+len(body))+body

def decode(path):
    data=path.read_bytes();count,reserved,total=struct.unpack_from('<IIQ',data,8)
    assert data[:8]==b'NGPUADD2' and reserved==0 and total==len(data)
    pos=24;out={}
    for _ in range(count):
        n,mode,raw_size,packed_size=struct.unpack_from('<IIQQ',data,pos);pos+=24
        name=data[pos:pos+n];assert name[-1:]==bytes([0]);name=name[:-1].decode()
        pos+=(n+7)&~7
        raw=zlib.decompress(data[pos:pos+packed_size]);pos+=(packed_size+7)&~7
        assert name not in out and len(raw)==raw_size
        out[name]=(mode,raw)
    assert pos==total
    return out

class FirmwareInjection(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='hes-fw-injection-')
        self.addCleanup(self.temp.cleanup)
        self.folder=Path(self.temp.name);self.fw=self.folder/'fw';self.fw.mkdir()
        self.source=self.folder/'source.gpuaddon';self.output=self.folder/'out.gpuaddon'

    def inject(self):
        with redirect_stdout(io.StringIO()),redirect_stderr(io.StringIO()):
            return INJECT.inject_ngpuadd2(self.source,self.fw,self.output)

    def test_wireless_only_preserves_existing_gpu_touch_and_other_entries(self):
        entries=[('firmware/gen80200_gmu.bin',0o640,b'old synthetic GPU'),
                 ('firmware/novatek_ts_fw.bin',0o644,b'old synthetic touch'),
                 ('lib/board.dylib',0o755,b'synthetic library'),
                 ('firmware/amss.bin',0o600,b'old synthetic amss')]
        original=addon(entries);self.source.write_bytes(original)
        (self.fw/'amss.bin').write_bytes(b'new synthetic amss')
        (self.fw/'m3.bin').write_bytes(b'new synthetic m3')
        self.assertEqual(self.inject(),2)
        expected={name:(mode,data) for name,mode,data in entries[:3]}
        expected.update({'firmware/amss.bin':(0o644,b'new synthetic amss'),
                         'firmware/m3.bin':(0o644,b'new synthetic m3')})
        self.assertEqual(decode(self.output),expected)
        self.assertEqual(self.source.read_bytes(),original)

    def test_one_update_preserves_missing_optional_radio_firmware(self):
        entries=[('firmware/amss.bin',0o644,b'old amss'),
                 ('firmware/bdwlan.elf',0o640,b'synthetic BDF'),
                 ('firmware/hmtbtfw20.tlv',0o600,b'synthetic BT patch'),
                 ('firmware/hmtnv20.bin',0o600,b'synthetic BT NVM')]
        self.source.write_bytes(addon(entries));(self.fw/'amss.bin').write_bytes(b'new amss')
        self.assertEqual(self.inject(),1)
        expected={n:(m,d) for n,m,d in entries};expected['firmware/amss.bin']=(0o644,b'new amss')
        self.assertEqual(decode(self.output),expected)

    def test_no_recognized_file_leaves_input_and_output_untouched(self):
        original=addon([('firmware/amss.bin',0o644,b'old synthetic amss')])
        self.source.write_bytes(original);self.output.write_bytes(b'existing unrelated output')
        (self.fw/'unrelated.bin').write_bytes(b'synthetic unrelated file')
        with self.assertRaises(SystemExit):self.inject()
        self.assertEqual(self.source.read_bytes(),original)
        self.assertEqual(self.output.read_bytes(),b'existing unrelated output')

    def test_full_update_replaces_each_selected_entry_once(self):
        old=[('firmware/'+name,0o600,b'old '+name.encode()) for name in INJECT.BOARD_FW_NAMES]
        self.source.write_bytes(addon(old))
        for name in INJECT.BOARD_FW_NAMES:(self.fw/name).write_bytes(b'new '+name.encode())
        self.assertEqual(self.inject(),len(old))
        self.assertEqual(decode(self.output),{'firmware/'+n:(0o644,b'new '+n.encode()) for n in INJECT.BOARD_FW_NAMES})

    def test_both_original_wifi_pairs_preserve_legacy_and_gpu_entries(self):
        legacy=[('firmware/amss.bin',0o600,b'synthetic original base firmware'),
                ('firmware/m3.bin',0o600,b'legacy renamed helper'),
                ('firmware/gen80200_gmu.bin',0o640,b'existing GPU')]
        self.source.write_bytes(addon(legacy))
        added=('amss20.bin','phy_ucode.elf','phy_ucode20.elf','hes_w00_bdwlan.elf')
        for name in added:(self.fw/name).write_bytes(b'synthetic '+name.encode())
        self.assertEqual(self.inject(),len(added))
        expected={n:(m,d) for n,m,d in legacy}
        expected.update({'firmware/'+n:(0o644,b'synthetic '+n.encode()) for n in added})
        self.assertEqual(decode(self.output),expected)

if __name__=='__main__':unittest.main()
