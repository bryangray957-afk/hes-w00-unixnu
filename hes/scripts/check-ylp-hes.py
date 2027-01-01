"""Check the YLP CPU capacity reference against saved HES hardware and compiled DTS."""
from pathlib import Path
import re,subprocess,sys
if not __debug__: raise SystemExit('run without -O')
root=Path(__file__).resolve().parents[2]
ylp=root/'private/honor-ylp-linux/board/honor-ylp-w00.dtsi'
reference=ylp.read_text()
live=root/'private/live.dtb'
built=Path(sys.argv[1])
def cells(blob,node,key):
    return [int(v) for v in subprocess.check_output(['fdtget','-tu',blob,node,key],text=True).split()]
enabled=[]
for i,unit in enumerate(('0','100','200','300','400','500','10000','10100')):
    node='/cpus/cpu@'+unit
    capacity=int(re.search(r'&cpu%d\s*\{\s*capacity-dmips-mhz\s*=\s*<(\d+)>;'%i,reference)[1])
    assert cells(live,node,'clocks')[-1]==int(i>=6)
    assert cells(live,node,'capacity-dmips-mhz')==[capacity]
    for key in ('capacity-dmips-mhz','dynamic-power-coefficient','reg'):
        assert cells(live,node,key)==cells(built,node,key),(node,key)
    keys=subprocess.check_output(['fdtget','-p',built,node],text=True).split()
    status=subprocess.check_output(['fdtget',built,node,'status'],text=True).strip() if 'status' in keys else 'okay'
    assert status in ('okay','ok','disabled'),(node,status)
    if status!='disabled':enabled.append(i)
assert enabled in ([0],list(range(8))),enabled
print(f'HES and YLP CPU capacities match. HES domain, power and topology verified with {len(enabled)} CPUs enabled.')
