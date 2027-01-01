# Touch joins shared Apps SMMU setup ownership

HesTouchDma previously selected/programmed a stream and context bank without the sleepable Apps SMMU lock already used by USB, storage and staged wireless. Its setup now holds that same lock from before the mapping/census through the final route readback. Failure cleanup inside setup uses an already-locked helper; it never recursively acquires the mutex.

Normal removal acquires the lock and rechecks the live stream/context after waiting. Failure to acquire or loss of ownership refuses the write. The caller halts further touch DMA and retains backing instead of reporting a completed removal. The transfer/completion path never holds the global lock across DMA. The underlying ARM64 register accessor now uses explicit non-writeback ldr/str instructions with barriers.

A host test compiles the production setup/removal/rollback block and real touch planner/table builder with register and lock substitutes. All nine scenarios passed ASan/UBSan: successful setup/removal, setup-lock refusal before MMIO, removal-lock refusal, foreign route replacement, invalid geometry, bad table inputs, census-to-recheck changes, failed context readback with nonrecursive rollback, and unavailable mapping. Every simulated SMMU access asserts lock ownership, bounds and the forbidden invalidation-offset exclusion. These are software checks, not real SMMU or IOKit validation.

The existing touch completion and pinned QcomGeniSpi integration suites passed all 43 cases, including a new removal-refusal case. The tests use simulated register timing; hardware touch/USB/storage regression remains required after a full kernel containing this change is built. Kernel #58 at 1a49155 predates this change. The tablet remains on accepted #55.

This closes one setup-serialization gap. It does not provide the pending exclusive WLAN stream/bank/ASID reservation, Radio/PCIe bring-up or Wi-Fi networking.
