# PCIe clock checkpoint after the accepted WLAN-release trial

The attended #62 RAM trial reached a macOS desktop with normal touch, as
reported directly by the user. Its CDC capture completed110.043 seconds
without disconnect. All20 MMIO pairs, both supply callback results,
the10/50ms delay boundaries and one WLAN reached=1/phase=RESET checkpoint
were observed. This accepts the short WLAN-high/PERST-low prefix. It does
not identify #60's reset cause or establish electrical/long-term behavior.

New explicit mode honorwifi=5 performs the same prefix and the existing
bounded PCIe clock sequence. It stops after the four clock-status checks
and before any PHY/RCG reconfiguration, root/endpoint access, link training,
firmware selection or DMA. PERST remains low. The separate HES WIFI CLOCK
record denotes an intentional stop, never physical-link/network readiness.
Success and uncertainty both retain supplies, votes and mappings without
cleanup, retry or falling through. Modes1/2/3/4 retain their behavior.

The actual C sequencer under GCC ASan/UBSan verifies44 operations and61ms
baseline delay, exact full-sequence prefix equivalence and the permitted
TLMM/clock addresses only. It injects failures before/after all44 I/O
positions, both supply failures, both domain and all four clock-status
timeouts, corrupt readback and invalid QMP. The previous366 full-path,
36 reset-low and40 WLAN-release fault cases remain. The actual C++ owner
harness covers20 process modes plus60 mapping failures, both mode5
outcomes, retained reset/map state, delays, one-shot startup and no
firmware/full-path continuation. Shared GCC and15 menu checks also pass.
Host tests are not evidence of hardware behavior.

This isolated source preserves frozen #62 and stable #55. A complete new
kernel build, final symbols/MMIO/stop-wrapper review, independent RAM
package decoding and fresh attended saved-work/direct-cable readiness
are still required for another device trial. The tablet's last confirmed
state is #62 macOS. No further device action is authorized by this change.
All integration/daily-use goals remain active.
