#include <stdint.h>
// Convert both edges, keeping adjacent rectangles contiguous.
static inline bool hesPanelRect(uint32_t r[4]) {
#ifdef HES_AREA54
    constexpr unsigned w=1800,h=2880,n=4;
#else
    constexpr unsigned w=1200,h=1920,n=6;
#endif
    if (!r[2] || !r[3] || r[0]>=w || r[1]>=h ||
        r[2]>w-r[0] || r[3]>h-r[1]) return false;
    for (unsigned i=0;i<2;++i) {
        const unsigned end=((r[i]+r[i+2])*n+2)/5;
        r[i]=(r[i]*n+2)/5;
        if (end==r[i] && r[i]==(i?2304u:1440u)) --r[i];
        r[i+2]=end>r[i]?end-r[i]:1;
    }
    return true;
}
