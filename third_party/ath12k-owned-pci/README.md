# Isolated Ath12k PCI, MMIO, MHI and BHI ownership overlay

These six files derive from UniXNU/Ath12kWifi commit
`247804bdb864f8ac7c7f3f105ed00954ebaae171`:

- `include/nw_abi.h`
- `shim/include/lx.h`
- `shim/include/lx_os.h`
- `src/nw_pci.c`
- `src/nw_mhi.c`
- `src/nw_wifi.c`

`source_manifest.json` binds each original Git blob and each modified file.
Original checkout comparison permits CRLF to LF conversion only. This directory
preserves the original file names and API identifiers; it is a source overlay,
not a complete component.

## What this overlay changes

1. **PCI MSI & mapping ownership (`src/nw_pci.c`, `include/nw_abi.h`)**:
   requires an explicit platform reservation before endpoint MSI writes, checks
   endpoint advertised capacity, rounds down to a power of two, validates the
   returned lease, confirms each configuration write with readback, writes
   Message Data as 16 bits, and retains the lease on uncertain disable or
   foreign-owner races. `lx_ioremap` requires a mapper and a complete span
   inside the registered BAR; no physical-pointer fallback remains. Devices with
   inherited enabled MSI, MSI-X only, or per-vector masking are refused.

2. **Checked word-only MMIO (`src/nw_pci.c`, `shim/include/lx.h`, `shim/include/lx_os.h`)**:
   adds shared fault latching (`nw_io_error` / `nw_io_fail`), BAR bounds and
   4-byte alignment checks (`nw_mmio_check`), non-writeback ARM64 `ldr`/`str`
   with barriers (`nw_mmio_read32` / `nw_mmio_write32`), and word-only bulk
   helpers (`nw_mmio_copy_from` / `nw_mmio_copy_to` / `nw_mmio_fill`) that
   refuse overlapping BAR/RAM spans and byte-width device accesses.

3. **Bounded MHI & BHI diagnostics (`src/nw_mhi.c`, `src/nw_wifi.c`)**:
   validates controller register sub-windows before calling checked MMIO,
   cleans up allocations on registration failure, guards `nw_mhi_power_up`,
   `nw_mhi_power_down`, `nw_mhi_unregister`, and `nw_mhi_pre_load` against NULL
   handles and latched I/O errors, and replaces unchecked BHI diagnostic reads
   in `nw_wifi.c` with `nw_mmio_bhi_snapshot()` over the full fixed and
   endpoint-relative register footprint.

## Shadow include requirement

Quoted includes inside `shim/include/lx_pci.h` (`lx_ath.h -> lx_skb.h ->
lx_net.h -> lx_os.h -> lx.h`) resolve relative to the including header's
directory first, so prepending `-I overlay/shim/include` alone is insufficient.
`scripts/prepare-hes-ath12k-pci.py` verifies exact overlay file-set equality
against `source_manifest.json` and materializes full shadow `include/` and
`shim/include/` trees in the fresh output directory before applying the six
overlaid files. Consumers must replace `-I <component>/shim/include` and
`-I <component>/include` with the prepared shadow directories.

## ABI & integration status

`NW_BOARD_OWNED_PCI_ABI=1` extends `nw_board`. Every component and board
consumer must be rebuilt together. An old binary or a legacy `msi_target`
callback alone is insufficient.

```sh
python3 scripts/prepare-hes-ath12k-pci.py --component /path/to/Ath12kWifi --out /tmp/hes-ath12k-overlay
python3 -m unittest discover -s tests -p 'test_hes_ath12k_*.py' -v
```

Remaining preintegration blockers include driver-wide DMA/interrupt shutdown
and quarantine across `nw_wifi_stop` / `remove` / unwind paths, and the real
shared board lease / ITS / SMMU owner. Because those are still missing, this
overlay remains excluded from the device kernel and every startup package. No
firmware, identity data, device register access or tablet action is part of
this directory.
