<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# Wi-Fi SMMU ownership integration

The isolated branch now has a retained cross-client resource registry under
HesAppsSmmuGuard. Touch, USB and the new Wi-Fi claim bridge share independent
stream-slot, context-bank and ASID masks. Claims survive releasing the mutex,
including a disabled or partially installed context. The lifecycle is Free,
Claimed, Installing, Active; an uncertain hardware outcome is Quarantined.
Cancellation is allowed only before beginning hardware writes. Retirement
requires the caller to verify quiescence, route removal, context disable and
context-local TLB synchronization; quarantined claims cannot retire.

Touch and USB now snapshot the registry and use exclusion-aware planners
under the same guard as their live census, claim, programming and final
readback. Touch reserves its existing ASID 0xa3; USB reserves its existing
ASID zero. Both refuse a repeated start with a retained claim, read back the
full programmed context, and do not enable after a TLB-sync timeout. Touch
restores the original route and verifies disable/sync before retiring; an
uncertain teardown quarantines. USB keeps its claim for the kernel lifetime.
The original planner interfaces remain wrappers for callers without held
resources. This protects these registered clients, not every SMMU user in
the platform: all remaining writers still need a separate audit.

The Wi-Fi bridge executes registry snapshot, live read-only hardware census,
dynamic resource choice and retained software claim in one acquired guard.
It requires an off-stack census workspace, preserves outputs on refusal,
and does not write any device register or publish a DMA grant. Its table
address comes exclusively from `hes_wifi_owned_view`: callers can no longer
inject a raw address. The actual owned arena must be initialized before
taking the shared guard; the bridge never allocates backing. The arena view
briefly takes the allocator lock after the shared guard. Arena operations
never acquire the shared guard, and its data/tables remain pinned for the
kernel lifetime. It has no production caller and is not permission to enable
DMA. This branch stays separate from production and the attended #59/#60/#61
link candidates.

An invalid stream-matching register may still belong to another software
owner. For example, installation can fail after reserving the entry but before
publishing VALID. `hes_wcn_smmu_exclusions.streams` now represents these held
slots. The planner skips them even when hardware looks unused. An exact WCN
route in a held slot refuses the whole plan: it cannot be replaced with a
duplicate WCN route elsewhere. Bank and ASID exclusions remain independent.

Host validation executes the actual registry/mutex, planners, Wi-Fi bridge
and extracted Touch/USB installers with sanitizer substitutes. It covers
15,000 competing claim lifetimes, both client startup orders, independent
resource conflicts, retained/quarantined claims, denied lock allocation,
31 Touch and 41 USB scenarios including individually lost writes, census
failures and 10,000 independently checked random censuses. An integration
harness also links the actual arena allocator, claim bridge, registry and
planners. It checks no-arena refusal without allocation or census, both data
and table allocation failures, all-stream conflict, actual table identity,
and pinned backing after a retained/quarantined claim, across four process
scenarios. These establish host behavior only. The updated optimized
registry/bridge stack frames were at most 464 bytes locally, below the
2048-byte bound. No hardware coexistence or universal ownership claim
follows from these tests.

The platform adapter still needs all of the following before this planner can
program hardware:

1. Exclusive PCIe/WCN ownership and verified quiescence of both streams.
2. Connect the arena-backed claim bridge to the exclusive production owner.
   Its actual allocator/claim connection is host-tested; IOKit allocation,
   pinned cache attributes and device use still need hardware validation.
3. Bounded context/route programming and final readback under the same lock.
   Only context TLBIASID is eligible; global TLBIALL is prohibited.
4. Explicit success, clean refusal and uncertain partial-install outcomes. An
   uncertain outcome keeps the claimed streams, bank, ASID, tables and arena
   pinned. Releasing the mutex must not release these reservations. It must
   not enter a retry path or publish a usable DMA grant.
5. Audit all other shared-SMMU clients, complete a full kernel build, and
   validate touch/USB/Wi-Fi coexistence on the tablet.

The existing `hes_wcn_smmu_stage1` helper expects two already owned exact routes;
it does not create them, establish their ownership or provide rollback for a
new dynamic allocation. Calling it immediately after a read-only resource
choice would leave the above requirements unmet. PCIe interrupt/MSI ownership
and the network driver attachment are separate unfinished work.
