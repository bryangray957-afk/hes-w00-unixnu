/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_WCN7850_SMMU_PLAN_H
#define HES_WCN7850_SMMU_PLAN_H
#include "HesWcn7850StageProto.h"
#ifdef __cplusplus
extern "C" {
#endif
#define HES_WCN_SMMU_MAX 128U

/* A lock-held live snapshot, never a boot-time allocation grant. Keep this
 * object off the kernel stack. Disabled banks need no TTBR/CONTEXTIDR reads. */
struct hes_wcn_smmu_census {
    uint32_t cr0, id0, id1, id2;
    uint32_t smr[HES_WCN_SMMU_MAX], s2cr[HES_WCN_SMMU_MAX];
    uint32_t sctlr[HES_WCN_SMMU_MAX];
    uint32_t cbar[HES_WCN_SMMU_MAX], cba2r[HES_WCN_SMMU_MAX], tcr[HES_WCN_SMMU_MAX];
    uint32_t ttbr0_hi[HES_WCN_SMMU_MAX], ttbr1_hi[HES_WCN_SMMU_MAX];
    uint32_t contextidr[HES_WCN_SMMU_MAX];
};
struct hes_wcn_smmu_exclusions {
    uint64_t reserved[2], shared[2], used_asids[4];
    /* Software-held stream slots, including invalid SMRs left quarantined
     * by an incomplete owner. A clear hardware VALID bit is not a lease. */
    uint64_t streams[2];
};
struct hes_wcn_smmu_plan {
    struct hes_wcn_reservation reservation;
    uint32_t stream[2]; /* RC 0x1400, EP 0x1401, respectively */
    bool reuse[2];
};
enum hes_wcn_smmu_choice {
    HES_WCN_SMMU_CHOSEN, HES_WCN_SMMU_INPUT, HES_WCN_SMMU_GEOMETRY,
    HES_WCN_SMMU_AMBIGUOUS, HES_WCN_SMMU_NO_STREAM,
    HES_WCN_SMMU_NO_BANK, HES_WCN_SMMU_NO_ASID
};

/* Both functions are read-only. The platform must hold HesAppsSmmuGuard from
 * census through eventual context/route programming and final readback. The
 * exclusive platform owner must separately quiesce both WCN streams; no
 * snapshot or planning result establishes that ownership or quiescence.
 * Failure makes census unusable (id0 is cleared). This helper reads only
 * documented aligned words inside HES_WCN_SMMU_SIZE; no TLBI registers. */
bool hes_wcn_smmu_census_read(const struct hes_wcn_pcie_io *,
    struct hes_wcn_smmu_census *);
/* On refusal out is unchanged. The exclusions carry reservations invisible
 * in hardware, including stream-slot reservations. Always exclude the last
 * two UFS banks and ASIDs 0/1/2/0xa3,
 * plus ASIDs observed in enabled Stage-1 banks. Both long-descriptor TTBRs
 * cover TCR.A1; short-descriptor contexts use CONTEXTIDR instead.
 * An exact disabled WCN route may be redirected; a live route, duplicate or
 * masked alias refuses. Merely choosing resources does not reserve them.
 * ttbr0 must belong to the caller's immutable, pinned, Normal-NC tables. */
enum hes_wcn_smmu_choice hes_wcn_smmu_choose(
    const struct hes_wcn_smmu_census *, const struct hes_wcn_smmu_exclusions *,
    uint64_t ttbr0, struct hes_wcn_smmu_plan *out);
#ifdef __cplusplus
}
#endif
#endif
