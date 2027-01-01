# Wi-Fi WLAN-release checkpoint after the attended reset-low trial

The attended #61 RAM trial reached a macOS desktop with normal touch, as
reported by the user. CDC completed 110.055 seconds without disconnect.
Eighteen MMIO before/after pairs, both supply callbacks, the 10 ms delay
boundaries and one HOLD reached=1/phase=RESET record were captured. This
accepts only the short supply/reset-low prefix. It does not prove electrical
correctness or identify the cause of #60's earlier reset.

Mode honorwifi=4 shares the exact original supply/reset-low prefix, raises
WLAN_EN using the original checked latch write, waits the original 50 ms,
then stops before PCIe clock operations. PERST stays low. Both success and
uncertainty retain the supply votes and mappings, return without firmware
selection or cleanup, and never retry or enter the full sequence. The
separate HES WIFI WLAN record identifies an intentional checkpoint, never
a working physical link or network interface. Modes 1/2 and the accepted
mode-3 reset-low checkpoint retain their behavior.

Actual C host tests compare the complete 18-operation low prefix with the
new 20-operation prefix, require only TLMM accesses, WLAN high/PERST low,
60 ms total delay and no endpoint/revision result. They inject failures
before/after all 20 I/O positions, both supply callbacks and invalid QMP.
The previous 366 full-sequence and 36 reset-low I/O fault cases remain.
The actual C++ startup-owner harness substitutes kernel services and the
sequencer to cover both new checkpoint outcomes, retained latch/map state,
no firmware/full-path fallthrough, 10/50 ms delays, one-shot startup and
all fifteen mapping failures. Host tests do not accept hardware behavior.

The source is isolated from frozen #61 and stable #55. A new kernel build,
final executable/MMIO review, independently decoded RAM package and fresh
attended readiness are required before a new device trial. The tablet's
last observed state is #61 macOS. This change authorizes no device action.
The full integration and daily-use goals remain active.
