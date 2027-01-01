#pragma once
// All three HES services share the Apps stream-match table. Keep slot
// selection and programming in the same critical section.
extern "C" void hes_smmu_acquire();
extern "C" void hes_smmu_release();
struct HesSmmuGuard {
    HesSmmuGuard(){hes_smmu_acquire();}
    ~HesSmmuGuard(){hes_smmu_release();}
    HesSmmuGuard(const HesSmmuGuard &)=delete;
    HesSmmuGuard &operator=(const HesSmmuGuard &)=delete;
};
