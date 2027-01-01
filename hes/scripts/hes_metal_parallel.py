"""Limit A840 parallel pixel initialization to the running compositor."""
from hes_baldur import OBJC, ROOT, replace
import hes_metal_wc

STAMP='a840-ws-parallel-reset-checked-wc-v2'
SWITCH='HES_DISABLE_PARALLEL_RESET'


def adapt(src):
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected isolated A840 stage')
    path=src/OBJC
    backend=src/'rust/backend-xnu-adreno/src/lib.rs'
    backend.write_text(hes_metal_wc.backend(backend.read_text()))
    mm=path.read_text()
    header=(ROOT/'hes/gpu/HesParallelReset.h').read_text().replace('#pragma once','')
    anchor='static HesCaReport hesUpdateTime;'
    mm=replace(mm,anchor,anchor+'\n'+header+'''
static std::atomic<bool> hesWsLive{false};
''')
    # Use the ordinary submit counter. No new service calls during login
    # and no forced clock, display mode, or boot-time deadline.
    anchor='        const bool hsPeriodic = !(n & 127u);'
    mm=replace(mm,anchor,anchor+'''
        if (n==128u && nm_v2_is_window_server_proc())
            hesWsLive.store(true,std::memory_order_release);''')
    mm=replace(mm,'                    if (hesWindowSubmit.active) {',
               '                    if (hesWindowSubmit.active && hesWsLive.load(std::memory_order_acquire)) {')
    mm=replace(mm,'const uint64_t hsStart = mainUpdate && hesWindowSubmit.depth == 1 && hesWindowSubmit.active',
               'const uint64_t hsStart = mainUpdate && hesCa && hesWindowSubmit.depth == 1 && hesWindowSubmit.active')
    mm=replace(mm,'''            const bool hsExact = hsSingle && info.cpu_ptr && info.size_bytes >= hsBytes &&''',
               '''            static const bool hsParallel = []() {
                const char *e = getenv("HES_DISABLE_PARALLEL_RESET");
                return !(e && *e && *e != '0');
            }();
            const bool hsExact = hsSingle && hesCa && info.cpu_ptr && info.size_bytes >= hsBytes &&''')
    mm=replace(mm,'            if (info.cpu_ptr) memset(info.cpu_ptr, 0, (size_t)hsBytes);',
               '''            HesParallelReset::run(info.cpu_ptr, (size_t)hsBytes, hsParallel && hsExact);''')
    path.write_text(dispatch(src,mm))


def dispatch(src,mm):
    # The extra fields describe the same external update, not a global
    # counter delta or a concurrent application. All IOKit reporting still
    # takes place on the old utility queue.
    ffi=src/'rust/native-metal-v2-ffi/src/lib.rs'
    with ffi.open('a') as f:
        f.write('''
#[unsafe(no_mangle)]
pub extern "C" fn nm_hes_take_ws_traffic() -> u64 {
    backend_xnu_adreno::hes_take_ws_traffic()
}
''')
    header=(ROOT/'hes/gpu/HesWsDispatch.h').read_text().replace('#pragma once','')
    mm=replace(mm,'struct HesCaCost {',header+'''
extern "C" uint64_t nm_hes_take_ws_traffic(void);
struct HesCaCost {
    uint64_t fillNs=0, traffic=0;
    unsigned decision=0;''')
    mm=replace(mm,'        cpuAtStart=cpu;', '''        cpuAtStart=cpu;
        (void)nm_hes_take_ws_traffic();''')
    mm=replace(mm,'        uint16_t words[16];','        uint16_t words[20];')
    anchor='        v[15]=uint16_t((cost.calls&480)|(cost.resets&31));'
    mm=replace(mm,anchor,anchor+'''
        v[16]=uint16_t(cost.decision&511);
        const auto traffic=cost.traffic;
        v[17]=traffic&511;
        v[18]=(traffic>>9)&511;
        v[19]=duration(cost.fillNs);''')
    # Read traffic before drain. The rendering thread can also submit work
    # inside the original finish callback, outside the measured scopes.
    mm=replace(mm,'                const auto hsCost = hsStart ? hesUpdateCost : HesCaCost{};',
               '''                auto hsCost = hsStart ? hesUpdateCost : HesCaCost{};
                if (hsStart) hsCost.traffic=nm_hes_take_ws_traffic();''')
    mm=replace(mm,'''                            for (unsigned i=0;i<16;++i)
                                nm_hes_stage(port, uint16_t(0x1000 + (i << 9) + slow.words[i]));''',
               '''                            for (unsigned i=0;i<20;++i)
                                nm_hes_stage(port, uint16_t(0x0800 + (i << 9) + slow.words[i]));''')
    anchor='            HesParallelReset::run(info.cpu_ptr, (size_t)hsBytes, hsParallel && hsExact);'
    mm=replace(mm,anchor,'''            const auto hsFillStart=hesCa ? clock_gettime_nsec_np(CLOCK_UPTIME_RAW) : 0;
'''+anchor+'''
            if (hesCa && hsFillStart) hesCa->fillNs+=clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-hsFillStart;''')
    mm=replace(mm,'                canAsync = HesWindowSubmit::candidate(',
               '                const unsigned hsMask = HesWsDispatch::flags(')
    anchor='                if (!canAsync && hesCa) hesCa->calls |= 256;'
    mm=replace(mm,anchor,'''                static const bool hsScheduled = [](){
                    const char *e=getenv("HES_DISABLE_WS_SCHEDULED");
                    return !(e && *e && *e!='0');
                }();
                canAsync=HesWsDispatch::async(hsMask,hesCa && hsScheduled);
                if (hesCa) {
                    hesCa->decision|=hsMask;
                    if (canAsync && hsMask==64) hesCa->decision|=256;
                    if (!canAsync) hesCa->calls|=256;
                }''')
    return mm
