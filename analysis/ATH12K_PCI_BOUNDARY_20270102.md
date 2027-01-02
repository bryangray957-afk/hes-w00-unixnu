# Ath12k PCI prerequisite repair, 2027-01-02

The confirmed PCI shim defects from ATH12K_PREINTEGRATION_20270102.md now have
an isolated source overlay in third_party/ath12k-owned-pci. Production commit
88b99be and the #55/#62/#63/#64/#65 packages remain unchanged. Nothing was sent
to the tablet and no device state is inferred beyond the user's last #62 report.

The patch requires a platform lease, honors advertised MSI capacity and returned
capacity, publishes only after verified endpoint programming, and performs a
confirmed disable before release. It retains uncertain ownership without retry,
rejects an IRQ-base mismatch, bounds descriptor lookups and physical mappings,
and prevents recursive double release. The raw physical-pointer mapping fallback
is removed. A per-vector-mask capability is explicitly unsupported pending a
separate mask owner. All ABI consumers must be rebuilt together.

Validation completed locally:

- GCC ASan/UBSan and independent Clang O2: complete modified PCI translation
  unit with RAM platform/type fixtures; 83 successful capacity/allocation cases,
  45 allocation I/O/readback faults, four rollback double faults, an outside-owner
  race, uncertain-free and malformed-input/mapping cases passed.
- Three changes that reintroduce upward rounding, release before disable, and
  the physical-pointer fallback all compile, then fail runtime assertions.
- Source provenance/output guards reject an unsupported component without
  creating output and reject output inside the component input.
- Actual component headers and prepared public dependency headers compile the
  modified complete PCI TU for arm64e-apple-ios27.0. Four required text symbols
  and the Mach-O architecture are checked. The local archive and every compiler
  input are recorded in build/fan-next/ath12k-pci-build-verified.

The archive is an isolated compile artifact. The full engine is not linked and
the device kernel is not rebuilt for a source overlay that it does not consume.
There is still no real platform reservation implementation, complete engine
teardown/quarantine, scalar MMIO boundary or hardware MSI validation. In
particular nw_wifi_stop and underlying remove/unwind code may free other
resources; the new PCI retention flag alone cannot make that code safe. This
patch must remain excluded from startup until those consumers are repaired.
Wi-Fi association, the macOS switch, Bluetooth and all original hardware goals
remain active. Existing #64 and #65 are available for later attended testing.
