#pragma once

// DF wire order. Count frames and notifications only, never coordinates or IDs.
extern "C" unsigned hes_touch_path[7];
#ifdef HES_TOUCH_DIAG
extern "C" unsigned hes_touch_live[7];
#endif
namespace hes {
enum class TouchCount : unsigned {
    BadPoints, Unconfirmed, Guarded, Noise, Paced, Notify, Unacked
};
inline void countTouch(TouchCount which){
    __atomic_add_fetch(hes_touch_path+unsigned(which),1u,__ATOMIC_RELAXED);
}
#ifdef HES_TOUCH_DIAG
// DC wire order. The same single producer runs the board loop and calls
// the sink synchronously. Include lifts so a blocked cancel remains visible.
enum class TouchLive : unsigned {
    Loops, Probes, SpiErrors, Frames, Failures, SendBegin, SendEnd
};
inline void countLive(TouchLive which){
    __atomic_add_fetch(hes_touch_live+unsigned(which),1u,__ATOMIC_RELAXED);
}
#endif
}
