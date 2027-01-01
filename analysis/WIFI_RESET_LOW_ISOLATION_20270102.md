# Wi-Fi reset-low prefix isolation after #60

The attended #60 trace returned to MagicOS. CDC stopped at 8.991 seconds
after both supply callbacks returned success and twenty captured MMIO pairs
completed. The last pair was GPIO16's output-latch read after raising
WLAN_EN, still in RESET. No CLOCKS transition or physical-link result was
captured. Android model/root/boot-completed were read back; pstore was empty.
Console interleaving and buffered output prevent assigning reset causality
to the last recorded operation. Electrical supply correctness is unproven.

Explicit honorwifi=3 runs the identical validated supply/reset prefix through
the 10 ms low interval, then stops with WLAN_EN and PERST kept low. It makes
no PCIe clock, PHY, endpoint or firmware-selection call. It retains the
single startup owner, supply votes and mappings, including on an uncertain
prefix failure. It never falls through or retries. The HES WIFI HOLD record
identifies an intentional checkpoint; it is not a successful link result.
Existing modes 1/2 retain the full link path. Traced long delays now have
before/after boundaries; polling delays do not emit per-iteration records.

This is a localization candidate, not a Wi-Fi fix. An attended successful
hold would distinguish the prefix from later WLAN release and PCIe work;
it would not establish which later operation failed. A failed hold would
keep supply/reset-low work in scope. Either case requires actual observation.

Local GCC ASan/UBSan tests execute the actual C sequencer with both a normal
link and the low-only prefix: 366 full-sequence I/O fault cases and 36 prefix
fault cases before/after side effects, both supply failures, malformed QMP,
and no reset release or non-TLMM access in the prefix. Actual C++ owner tests
substitute kernel services and the sequencer, covering both prefix outcomes,
one-shot behavior and all fifteen map failures in both normal and hold mode.
These tests prove host behavior only. Full kernel build, final instructions,
exact packaging and attended testing remain required. Stable #55 and the
already tested #60 EFI are unchanged; no new device action is authorized
by this source change.
