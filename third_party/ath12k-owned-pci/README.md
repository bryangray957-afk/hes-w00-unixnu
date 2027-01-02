# Isolated Ath12k PCI ownership overlay

These two files derive from UniXNU/Ath12kWifi commit
247804bdb864f8ac7c7f3f105ed00954ebaae171. source_manifest.json binds each
original Git blob and each modified file. Original checkout comparison permits
CRLF to LF conversion only. This directory preserves the original file names
and API identifiers; it is a source overlay, not a complete component.

The PCI shim now requires an explicit platform reservation before endpoint MSI
writes, checks the endpoint's advertised message capacity, rounds down to a
power of two, validates the returned lease, and confirms each configuration
write. It writes Message Data as 16 bits, preserving adjacent register state.
It publishes descriptors only after the enable transaction reads back correctly.
The lease IRQ base must match the dispatcher's board IRQ base.

Freeing vectors first disables and reads back MSI. A failed write whose effect
is independently confirmed may finish cleanup. An uncertain disable or a change
of ownership before programming retains the reservation, latches an error and
prevents automatic retry. The release callback cannot recursively release the
same lease. The device, descriptors and old reservation stay unavailable to new
allocations after an I/O fault. lx_ioremap requires a mapper and a complete
returned span inside the registered BAR; it never substitutes a physical pointer.

Devices with inherited enabled MSI, MSI-X only, or per-vector masking are
refused. Per-vector masking needs its own reviewed mask owner and is deliberately
unsupported by this overlay. No claim is made that every WCN7850 capability
layout has been observed on this tablet.

NW_BOARD_OWNED_PCI_ABI=1 extends nw_board. Every component and board consumer
must be rebuilt together. A lease must keep the platform owner, IRQ route and
target storage alive; io_fault must quarantine work without freeing retained
DMA/MSI. An old binary or a legacy msi_target callback alone is insufficient.
The actual platform lease implementation and complete transport teardown are
still missing, so this overlay is excluded from the device kernel and every
startup package. The existing full engine's stop/unwind paths have not been
made safe by this PCI-only change.

Prepare into a fresh output directory while keeping the component input intact:

    python3 scripts/prepare-hes-ath12k-pci.py --component /path/to/Ath12kWifi --out /tmp/hes-pci-overlay
    python3 -m unittest discover -s tests -p 'test_hes_ath12k_pci.py' -v

The host tests compile the complete modified PCI translation unit using small
RAM platform/type fixtures. They cover allocation and cleanup failures,
readback mismatch, capacity, malformed leases, ownership races, retained
resources, mapping spans and recursive release. Separate local compilation
uses the original component's actual headers and prepared pinned headers for
arm64e-apple-ios27.0; its archive is a compile artifact, not a linked driver.
Three temporary regressions must compile and then fail their runtime assertions.

Remaining preintegration work includes bounds and scalar MMIO across the shim,
MHI error propagation, complete BHI diagnostic bounds, real shared SMMU/ITS/MSI
ownership, and driver-wide DMA/interrupt shutdown. No firmware, identity data,
device register access or tablet action is part of this directory.
