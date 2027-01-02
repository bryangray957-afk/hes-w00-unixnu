"""Compile the HES-W00 .117 DT-selected Bluetooth RF file into a private overlay."""
import hashlib
from pathlib import Path
import re
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[2]
STOCK = ROOT / 'private/hes-android/stock-117/tree/vendor/bt_firmware/image'
FILES = {
    'bt_qcom_nvm': ('hmtnv20.b2e', '2ff4459acf0e79dcd3e578c418796754275834bb0c194fc901488e03812c42cb'),
    'bt_honor_rf_cfg': ('hn_bt_rf_hes_an00', 'e27d73766c57b53b060ce728784196aad56d7e40643ea2b494535dd573dbe3f4'),
}
EXPECTED = {36:(519,60,1),83:(1930,15,9),87:(2237,160,160),217:(6456,80,80),220:(6704,228,2)}


def records():
    data = []
    for prop, (name, digest) in FILES.items():
        selected = subprocess.check_output(['fdtget', ROOT / 'private/live.dtb',
                                            '/honor_bluetooth_info', prop], text=True).strip()
        blob = (STOCK / name).read_bytes()
        if selected != name or hashlib.sha256(blob).hexdigest() != digest:
            raise ValueError(f'Hamilton .117 {prop} mismatch')
        data.append(blob)
    nvm, config = data
    # HnReadOneTlv uses decimal tag and offset, hexadecimal value.
    lines = config.decode('ascii').splitlines()
    if len(lines) != 3*252:
        raise ValueError('HES RF file length')
    seen = set()
    rows = []
    for i in range(0,len(lines),3):
        row = re.fullmatch(r'Tag(\d+) Offset(\d+) Value([A-Fa-f0-9]{2})', ' '.join(lines[i:i+3]))
        if not row:
            raise ValueError('HES RF syntax')
        tag, offset, value = int(row[1]), int(row[2]), int(row[3],16)
        base, size, _ = EXPECTED[tag]
        if (tag,offset) in seen or offset >= size or struct.unpack_from('<HH',nvm,base-12) != (tag,size):
            raise ValueError('HES RF tag layout')
        seen.add((tag,offset))
        rows.append((tag,offset,value))
    for tag, (_,_,count) in EXPECTED.items():
        if sum(1 for t,_ in seen if t==tag) != count:
            raise ValueError('partial HES RF tag')
    return nvm, rows


def tables():
    import os
    if os.getenv('HES_PUBLIC_CI')=='1':
        return ('#define HES_PUBLIC_CI_BT_RF_RUNTIME 1\n'
                'extern "C" {\n'
                'extern hes::HamiltonRfByte hesRf117[252];\n'
                'extern uint32_t hesRf117Count;\n'
                'hes::HamiltonRfByte hesRf117[252] = {};\n'
                'uint32_t hesRf117Count = 0;\n'
                '}\n')
    nvm, rows = records()
    parts = ['static constexpr hes::HamiltonRfByte hesRf117[]={']
    for tag,off,value in rows:
        pos = EXPECTED[tag][0]+off
        parts.append(f'    {{{pos},{nvm[pos]},{value}}},')
    return '\n'.join(parts)+'\n};\n'
