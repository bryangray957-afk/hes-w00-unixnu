"""Run with uv run --with pillow --with zxing-cpp python hes/scripts/test-capture170.py."""
from pathlib import Path
import subprocess
from read154 import photo, records

work = Path("private/d170-work")
for mode, stage in enumerate((0xf9,0x50,0x49,0x39,0x56,0x45,0x56,0x81,0xa1,0xa1,0xc1)):
    raw = subprocess.check_output([str(work/"test-plan153-host"), "-v plan153=832", str(mode)])
    record, = records(raw[i:i+1] for i in range(len(raw)))
    assert photo(work/f"replay-{mode}.pgm") == record
    assert int(record["rows"]["A"][0],16) == stage
    assert record["ep0_replay_ok"] == record["page_audit_ok"] == (mode in (0,8,9,10))
    assert record["ttbr_roundtrip"] == (mode < 8 or mode == 10)
    assert record["high_ttbr_roundtrip"] == (mode < 8)
    assert record["tcr2_read"] == ("FFFFFFFF" if mode in (8,9) else "00038091" if mode==10 else "00038071")
    assert record["tcr2_xor"] == (None if mode in (8,9) else "00000080" if mode==10 else "00000060")
    assert record["sctlr_cycle_ok"] == (mode < 8)
    assert not record["hardware_dma_tested"]
print("D170 eleven QR, byte stream and status checks passed")
