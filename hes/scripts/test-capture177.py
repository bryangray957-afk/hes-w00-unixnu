"""Run with uv run --with pillow --with zxing-cpp python hes/scripts/test-capture177.py."""
from pathlib import Path
import subprocess
from read154 import photo, records

work = Path("private/d177-work")
for mode, stage in enumerate((0xfb,0x50,0x49,0x39,0x56,0x45,0x56,0x81,0xa1,0xa1,0xc1,0xc1,0xc1,0xf1,0xfc,0xfd,0xf3,0xfd,0x39,0xf1,0xf3,0xf3,0xf3)):
    raw = subprocess.check_output([str(work/"test-plan153-host"), "-v plan153=832", str(mode)])
    record, = records(raw[i:i+1] for i in range(len(raw)))
    assert photo(work/f"replay-{mode}.pgm") == record
    assert record["disabled_address_roundtrip"]==(mode in (0,14,15,17))
    if mode in (0,14,15,17):stage=0xfe
    assert int(record["rows"]["A"][0],16) == stage
    assert record["ep0_replay_ok"] == record["page_audit_ok"] == (mode in (0,8,9,10,11,12,13,14,15,16,17,19,20,21,22))
    assert record["ttbr_roundtrip"] == (mode < 8 or mode >= 10)
    assert record["high_ttbr_roundtrip"] == (mode < 8 or mode>=13)
    assert record["tcr2_read"] == ("FFFFFFFF" if mode in (8,9) else "00038091" if mode==10 else "00038071")
    assert record["tcr2_xor"] == (None if mode in (8,9) else "00000080" if mode==10 else "00000060")
    assert record["sctlr_cycle_ok"] == (mode < 8 or mode>=13)
    assert record["local_sync_ok"] == (mode < 8 or mode>=13)
    if mode in (11,12):assert record["high_status"] == (0x43 if mode==11 else 0x53)
    if mode==13:
        assert record["usb_flags"]==0x630 and record["usb_snapshot_complete"]
        assert record["usb_observations"]==["ep0_out_busy","ep0_in_busy","device_events","device_address"]
    if mode>=14:assert record["reset_stage"]==[6,6,2,6,0,0,1,1,1][mode-14]
    assert record["event_address_cleared"]==(mode in (0,14,15,17))
    if mode>=20:
        assert record["guard_phase"]==2
        assert record["guard_failures"]==[["dctl"],["dsts"],["dctl","dsts"]][mode-20]
        assert record["first_observed"]==("00420005" if mode==21 else "00000100")
    assert not record["hardware_dma_tested"]
print("D177 23 QR, byte stream and status checks passed")
