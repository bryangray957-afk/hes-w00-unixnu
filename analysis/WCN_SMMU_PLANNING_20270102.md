# WCN exclusive-resource planning

This change adds read-only census and dynamic choices for the next production
Wi-Fi owner. It does not reserve resources, program SMMU routes, enable bus
mastering, transfer firmware or attach a network interface. No startup path
calls it yet. In particular it does not change the #59 physical-link candidate.

The caller must already own and quiesce both WCN streams, hold the common
`HesAppsSmmuGuard` from census until context/route setup and final readback,
and pass any reservations invisible in the live registers. An allocation
snapshot alone cannot authorize hardware writes. Existing Stage grants and
`hes_wcn_stage_plan` remain the final reservation validation interface.

The census validates geometry before following context addresses and only
reads bounded aligned words. It never reads or writes invalidation registers.
Failed reads invalidate the census rather than leaving a reusable old header.
It reads ASIDs according to enabled context format: Stage-2-only contexts have
no Stage-1 ASID, short-descriptor Stage-1 contexts use CONTEXTIDR, and long
descriptors use both TTBR high words (including TCR.A1). It does not interpret
the high TCR word at +0x34 as an AArch64 CONTEXTIDR.

The planner rejects a live WCN route, duplicate route, masked WCN alias,
malformed translation target, unsupported geometry, or exhausted resources.
Exact disabled WCN routes can be selected for later redirection. Unrelated
routes reserve their referenced banks even when those banks are disabled.
It excludes Stage-2-only banks, the last two storage banks, enabled banks,
external reservations and ASIDs 0/1/2/0xa3. Those four ASID exclusions are
conservative platform policy, not a claim that every device shares one SMMU.
All refusal paths leave the output unchanged.

Validation on WSL Ubuntu-24.04 used the actual production C implementation
and existing Stage validation linked with GCC ASan/UBSan:

```
python3 -m unittest discover -s tests -p test_hes_wcn_smmu_plan.py -v
```

The host test covers all context formats, exact/absent/ambiguous routes,
bank 125 and upper-word bitsets, ASID 255, reserved touch ASID, external
exclusions, 50 injected read failures/all-ones responses, and 10,000 independent
randomized resource censuses. It forbids writes through its I/O callback.
The C source also compiles for `arm64e-apple-ios27.0`; optimized GCC stack
frames are 8/128/272 bytes (geometry/census/choice). These results do not
validate device-register accessibility, live ownership, IOKit or radio DMA.

Remaining integration: platform ownership grant, immutable arena/table
validation, context/route programming under the shared lock, final MMIO
instruction inspection, PCIe MSI/interrupt ownership, and engine handoff.
