#pragma once
// Boot milestones shared by the Goodix worker, device startup and telemetry.
enum class TouchStage : unsigned {
    Linked=1, Starting=2, WaitDesktop=3, WaitSubmit=4, HidInit=5,
    ControllerInit=6, Reading=7, FirstFrame=8, Baseline=9
};
extern "C" unsigned hes_touch_stage;
namespace hes {
inline bool touchReleasedRails(unsigned stage,unsigned readingMs){
    // Reading follows the last TCS0 transaction and transport setup.
    // Wait briefly for an actual frame. A quiescent sensor or a stopped
    // worker (bit 7) must not prevent the radios from starting.
    return (stage&0x80u) || stage==unsigned(TouchStage::Baseline) ||
           stage==unsigned(TouchStage::FirstFrame) ||
           (stage==unsigned(TouchStage::Reading) && readingMs>=1000);
}
}
