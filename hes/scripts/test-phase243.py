"""Replay the original D243 photo with each removal marker."""
import zlib
from read154 import decode

def replay(tag, end="0000000C", word="93421421"):
    raw = f"HES243-0000003800080005A4CA12FF2430A11F{tag}8BB0C30{word}DF1CE001BC4C828000000400{end}-".encode()
    return decode(raw + f"{zlib.crc32(raw):08X}".encode())

old = replay("E")
assert "irq_removal_phase" not in old
for tag, phase in zip("ABC", ("before_start_marker", "after_start_marker", "both")):
    result = replay(tag)
    assert result.pop("irq_removal_phase") == phase
    result["rows"] = old["rows"]
    assert result == old
print("D243 photo compatibility and three timing markers passed")

for tag, stage in enumerate(("map_window","publish","observe_to_100ms","request_check",
                             "observe_to_1s","observe_to_3s","inspect_transport","sample_power",
                             "release_or_later"), 1):
    result = replay(str(tag))
    assert result.pop("first_irq_removal_stage") == stage
    assert result.pop("irq_removal_phase") == "after_start_marker"
    result["rows"] = old["rows"]
    assert result == old
print("D243 nine post-start intervals passed")

assert "power_at_irq" not in old
for seconds in range(9):
    record=replay("5",f"0009A42{seconds}")
    assert record["seconds"]==seconds and record["reset_code"]==9
    power=record["power_at_irq"]
    assert power["register"]=="setting_nonzero" and power["unregister"]=="nonzero_return_zero"
    assert power["final_level_capped_7_or_zero_if_unavailable"]==2
print("Power markers, countdown and reset errors passed")

for kind, label in enumerate(("pending","zero","positive","negative")):
    r=replay("5",f"{0xd064+(kind<<3):04X}C226")
    assert r["reset_code"]==0 and r["seconds"]==6
    x=r["first_nonzero_power"]
    assert x["level_capped_7"]==4 and x["result"]==label
    assert x["registered"] and x["unregistered"] and not x["overlap"]
assert "first_nonzero_power" not in replay("5","0000C226")
assert replay("5","0000C226")["seconds"]==6
print("First nonzero power trace passed")

for mask in range(32):
    r=replay("5",f"{0xb06c|(mask<<7):04X}C225")
    assert r["reset_code"]==0 and r["seconds"]==5
    assert r["first_nonzero_power"]["result"]=="zero"
    assert "overlap" not in r["first_nonzero_power"]
    flags=r["event_source_trace"]
    assert flags["unregister_in_free"]==bool(mask&2)
    assert flags["unregister_in_detach"]==bool(mask&16)
    assert sum(int(flag)<<i for i,flag in enumerate(flags.values()))==mask
print("D243 event source flags passed")

legacy=replay("5","BE6CC227")
assert "workloop_removal" not in legacy
for tag, route in (("8","not_observed"),("9","releaseEventChain"),("A","mRemoveEvent"),("C","both")):
    for mask in range(32):
        raw=(mask<<7)|0x6c
        old=replay("5",f"B{raw:03X}C227")
        r=replay("5",f"{tag}{raw:03X}C227")
        assert r.pop("workloop_removal")==route
        r["rows"]=old["rows"]
        assert r==old
print("D243 all 128 WorkLoop route and event combinations passed")

r=replay("5","FE6CC228")
assert r["workloop_removal"]=="mRemoveEvent" and r["removal_call_delta"]==0x93421421
assert not r["timeline"] and "register" not in r["irq_snapshots"]
assert r["seconds"]==8 and r["reset_code"]==0
print("D243 caller encoding passed")

for stage,name in enumerate(("no_sample","buffer_failed","buffer_created","command_failed",
                             "command_created","command_created","descriptor_ok","descriptor_failed")):
    value=(stage<<28) | (0x080002bd if stage==7 else 0)
    r=replay("5","EE6CC228",f"{value:08X}")
    assert r["event_dma"]==dict(stage=name,mapper_argument=None if stage<4 else stage in (5,7),
                                ioreturn_low27=None if stage<6 else (0x2bd if stage==7 else 0))
    assert r["workloop_removal"]=="mRemoveEvent" and not r["timeline"]
print("D243 DMA stages passed")

for bits in range(256):
    r=replay("5","EE6CC228",f"D602BD{bits:02X}")
    e=r["event_registers"]
    assert r["event_dma"]=={"stage":"descriptor_ok"}
    assert e.pop("first_error_low16")== (0x2bd if bits&8 else None)
    assert sum(int(v)<<i for i,v in enumerate(e.values()))==bits
    assert r["workloop_removal"]=="mRemoveEvent" and not r["timeline"]
print("D243 all 256 register and enable combinations passed")
