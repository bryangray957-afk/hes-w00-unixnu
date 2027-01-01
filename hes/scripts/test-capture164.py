"""Run with uv run --with pillow --with zxing-cpp python hes/scripts/test-capture164.py."""
from pathlib import Path
import subprocess
from read154 import photo, records

work = Path("private/d164-work")
for mode, stage in enumerate((0xb9,0x50,0x49,0x39,0x56,0x45,0x56,0x81,0xa1,0xa1)):
    raw = subprocess.check_output([str(work/"test-plan153-host"), "-v plan153=832", str(mode)])
    record, = records(raw[i:i+1] for i in range(len(raw)))
    assert photo(work/f"replay-{mode}.pgm") == record
    assert int(record["rows"]["A"][0],16) == stage
    assert record["ep0_replay_ok"] == record["page_audit_ok"] == (mode in (0,8,9))
    assert record["ttbr_roundtrip"] == (mode < 8)
    assert not record["hardware_dma_tested"]
print("D164 ten QR, byte stream and status checks passed")
