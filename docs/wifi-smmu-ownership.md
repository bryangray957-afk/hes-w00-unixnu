<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# Wi-Fi SMMU ownership integration

The live census and resource planner are read-only building blocks. They are
not a platform reservation, a context programmer, or permission to enable DMA.
They currently have no production startup caller. The isolated development
branch must stay separate from the attended #59/#60 link trials.

An invalid stream-matching register may still belong to another software
owner. For example, installation can fail after reserving the entry but before
publishing VALID. `hes_wcn_smmu_exclusions.streams` now represents these held
slots. The planner skips them even when hardware looks unused. An exact WCN
route in a held slot refuses the whole plan: it cannot be replaced with a
duplicate WCN route elsewhere. Bank and ASID exclusions remain independent.

The corresponding host test executes the actual C planner with sanitizer
instrumentation. It covers fully held tables, exact RC/EP conflicts, stream
slots 126/127, one remaining slot, unchanged census/exclusion inputs, and
10,000 independently checked randomized censuses including software leases.
This establishes planner behavior on synthetic inputs only.

The platform adapter still needs all of the following before this planner can
program hardware:

1. Exclusive PCIe/WCN ownership and verified quiescence of both streams.
2. One cross-owner reservation registry, used by touch, USB and Wi-Fi under
   `HesAppsSmmuGuard`. The registry must include incomplete/disabled owners; a
   Wi-Fi-private list would not protect the other users of the shared SMMU.
3. A live census, resource choice and registry claim held in one lock scope,
   with pinned immutable Normal-NC tables supplied by the actual owned arena.
4. Bounded context/route programming and final readback under the same lock.
   Only context TLBIASID is eligible; global TLBIALL is prohibited.
5. Explicit success, clean refusal and uncertain partial-install outcomes. An
   uncertain outcome keeps the claimed streams, bank, ASID, tables and arena
   pinned. Releasing the mutex must not release these reservations. It must
   not enter a retry path or publish a usable DMA grant.

The existing `hes_wcn_smmu_stage1` helper expects two already owned exact routes;
it does not create them, establish their ownership or provide rollback for a
new dynamic allocation. Calling it immediately after a read-only resource
choice would leave the above requirements unmet. PCIe interrupt/MSI ownership
and the network driver attachment are separate unfinished work.
