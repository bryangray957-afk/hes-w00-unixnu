"""Compare the IOLog and QR output of the same six offline kernel probes."""
from pathlib import Path
from read154 import records, photo
import subprocess

work = Path("private/d154-work")
stages = [0x67, 0x50, 0x49, 0x39, 0x56, 0x45]
for mode, expected in enumerate(stages):
    raw = subprocess.check_output([str(work/"test-plan153-host"), "-v plan153=832", str(mode)])
    log, = records([raw])
    screen = photo(work/f"replay-{mode}.pgm")
    assert log == screen
    assert int(screen["rows"]["A"][0], 16) == expected
    assert screen["software_trial_ok"] == (mode == 0)
    print("D154 QR and IOLog match", mode, screen["rows"]["A"])
