# Honor Wi-Fi physical link integration

The opt-in honorwifi=1 path now reaches the production startup dispatcher,
shared WCN/PHY supply owners, PCIe clock/reset/PHY initialization, endpoint
identification, BAR forwarding and the revision-aware original firmware cache.
It is a physical-link diagnostic, not a network driver or Wi-Fi acceptance.
There is no new EFI or tablet observation for this change.

## Source and adaptation

Sequence inputs are pinned Honor 8f78c3a0de1e1c803d7ae1dc0eb5a20ac06dc9f0
hes/daily/build.py and Iceland
ed9dc17c91cfc994d755c8bc76c2de70aed3c20d
package/wifi/IcelandWifiPower.inc / IcelandWifiPcie.inc.
Source digests are recorded in the third-party manifest. Preserve the existing
BSD license notice. The Honor composition changes the endpoint to 17cb:1107
and supplies this tablet's Gen3 single-lane QMP sequence. Imported comments
about a different board's Gen3x2 PHY are not evidence for HES-W00.

The private QMP payload is a bounded LE {u16 offset,u8 value,u8 delay_us}
array named wifi-qmp.bin, precached before the addon is discarded. Its first
entry must be PCS power-down=3. Reset release and start are excluded from the
array and issued by the sequencer after switching the pipe clock. Local
preparation compared every row to this tablet's DT and the composed Honor
input. No table, DT, firmware, identity or private digest is committed.

Unlike a direct copy of the reference runtime, the production path uses the
retained shared RSC/SPMI supply adapter, latches reset low before enabling GPIO
outputs, checks register readbacks, bounds every wait, disables decoding while
sizing BAR0, rejects an unexpected 2 MiB BAR/type/identity/class, writes zero to
PCI status W1C bits and observes BAR0+0x224 before selecting the original
AMSS/PHY firmware pair. It never forces a revision-2 firmware default.

## Ownership and limits

The explicit argument consumes Wi-Fi startup even for an invalid value.
Combining it with legacy hes-wifi is rejected. The worker is created at most
once and waits for the first display flip. Invalid/missing QMP or mapping
failure releases all mappings before any supply or MMIO write. Hardware
failure never replays a sequence: mappings and supplies stay retained, and
only the owned WLAN/PERST output latches receive best-effort isolation.

Only bounded register windows are accessible through the shared explicit ARM64
non-writeback ldr/str accessors. There is no fixed DMA mapping, SMMU access,
SID LUT programming, MSI, Bluetooth reset, host-SOL or network attachment.
Both root and endpoint Bus Master remain disabled. Retained power and the
link-only mode have no standby-power acceptance.

The three shared AP clock vote words also use one retained GPU/touch/WLAN
owner; see SHARED_GCC_VOTES_20270102.md. Disjoint bit fields are insufficient
to make independent read-modify-write sequences safe.

The active radio still needs exclusive SMMU stream/bank/ASID ownership,
Ath12k platform callbacks, bounded engine MMIO, interrupt delivery and the
production Ethernet/Wi-Fi ABI. Firmware transfer, scan, association, HCI and
pairing remain unproven. This path cannot establish Wi-Fi connectivity.

## Validation

The actual C sequencer and firmware selector passed GCC ASan/UBSan with an
ordered device substitute: 366 I/O failures before/after write side effects,
both supply failures, clock/RCG/PHY/link timeouts, wrong endpoint/revision
reads, BAR/decode and W1C checks, latch-before-output order and no-DMA rules.
These are host simulations, not electrical timing measurements.

The actual C++ runtime passed 28 ASan/UBSan process scenarios with substituted
kernel services/sequencer: absent/invalid/conflicting arguments, one-shot
startup, thread/display failure, all 15 mapping failures, short/null mappings,
missing/malformed QMP, successful retention and failed-link/firmware isolation.
The tests also exercise the actual bounded MMIO wrapper on host memory.
Full kernel compilation, final instruction inspection and attended regression
of changed touch/power paths are still required before a test package.
