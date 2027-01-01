"""Build the worker and power source from the generated .117 driver, apart from device I/O."""
from pathlib import Path
from runpy import run_path
import sys
src=run_path('hes/daily/battery.py')['compose'](qbg=True)
def take(a,b):
    assert src.count(a)==1
    return src[src.index(a):src.index(b,src.index(a))]
staged=Path(sys.argv[1])
(staged/'battery-packets.inc').write_text(take('alignas(8) static const uint32_t hesBatteryModel',
                                              'static_assert(sizeof(hesBatteryModel)').replace('alignas(8)','_Alignas(8)'))
(staged/'battery-monitor.inc').write_text(
    take('extern "C" unsigned hes_typec_state(){','extern "C" unsigned hes_dp_state(')+
    take('class AppleSmartBattery :','OSDefineMetaClassAndStructors(')+
    take('struct BattWorkerCtx {','uint64_t nowMs() {')+
    take('void logBat(','bool connect(')+
    take('void monitor(BattWorkerCtx *c){','void batteryWorker('))
