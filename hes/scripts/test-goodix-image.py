"""Verify the HES touch entry in a release or HES_KERNEL_ONLY output directory."""
from pathlib import Path
import sys,subprocess,re,plistlib
root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'upstream/kits/XnuPrelink'))
from kc_image import Image
if not __debug__:
    raise SystemExit('requires assertions')
base=Path(sys.argv[1])
standalone=(base/'kernel.macho').is_file()
work=base if standalone else base/'d121-work'
kernel=work/'kernel.macho'
data=kernel.read_bytes()
info=Image(data)
sec=next(s for s in info.segments if s['name']=='__PRELINK_INFO')
entries=plistlib.loads(data[sec['fileoff']:sec['fileoff']+sec['filesize']].split(b'\0')[0])['_PrelinkInfoDictionary']
assert any(e.get('CFBundleIdentifier')=='com.apple.iokit.IOHIDFamily' for e in entries)
symbols=subprocess.check_output(['xcrun','nm',kernel],text=True)
def sym(name):
    return int(re.search('(?m)^([0-9a-f]+) S _'+name+'$',symbols)[1],16)
for name in ('hes_goodix_irq','native_hid_touch_allocate','hes_start_digitizer','geni_spi_transfer','armcpu_spi_share','qcom_rpmh_active_request','hes_touch_frame'):
    sym(name)
if '#define HES_TOUCH_GPI 1' in (work/'display/HesProbe.cpp').read_text():
    sym('hes_touch_attach')
    assert all(mark in data for mark in (b'MARK THP BUS %s',b'MARK THP BUS STOP',b'MARK THP SPI FAIL'))
    print('Goodix SE2 GPI route transition and transport markers linked')
    # Standalone builds have no archived source tree. Require the current
    # markers in the binary itself, independent of the live checkout.
    source=work/'hes/package/HesTouchBoard.cpp'
    board=source.read_text() if source.is_file() else ''
    if standalone or 'markTransport("IDENT"' in board:
        assert b'IDENT\0' in data and b'HEADER\0' in data
        print('Goodix firmware layout and short header classification included')
    if standalone or 'markTransport("AFE"' in board:
        sym('hes_goodix_start_frames')
        sym('hes_goodix_sleep')
        assert b'AFE\0' in data
        print('Goodix runtime reporting commands and result marker included')
    if standalone or 'markTransport("REJECT"' in board:
        assert all(mark in data for mark in (b'MARK THP EDGE ISR',b'MARK THP EDGE LATCH',
                                            b'MARK THP LEVEL LOW',b'REJECT\0'))
        print('Goodix ISR, latch, low level and full-frame rejection markers linked')
    if standalone or 'markTransport("MATRIX"' in board:
        assert b'MATRIX\0' in data and b'ROUTE\0' in data
        if not standalone:
            assert 'Reference reference[2]' in (source.parent/'HesGoodix.h').read_text()
        print('Goodix route and matrix format markers linked')
for caller,callee in [('hes_note_frame','hes_first_mark'),('hes_first_mark','hes_touch_boot')]:
    start,target=sym(caller),sym(callee)
    assert any(int.from_bytes(info.read(pc,4),'little')==(0x94000000|(((target-pc)//4)&0x3ffffff)) for pc in range(start,start+100,4)),caller
hid=(work/'display/touch/NativeHidInput.cpp').read_text()
if 'hes_hid_report(' in hid:
    for name in ('hes_hid_was_paired','hes_hid_report'):
        sym(name)
    assert 'hes_hid_report(hesPaired,downCount,slot,result,before);' in hid
    assert all(mark in data for mark in (b'MARK THP FILTER FLOOD\0',b'MARK THP CHECKSUM RECOVERED\0',
                                        b'MARK THP REPORT %u %u %u %x\0'))
    print('Goodix checksum recovery, Iceland filter and HID outcome reporting linked')
assert 'transformCoordinate(xs[i],23040),y=transformCoordinate(ys[i],36864)' in hid
assert 'entry->metaCast("IOHIDEventService")' in hid
assert all(mark in data for mark in (b'MARK THP FRAME',b'MARK THP CONTACT',b'MARK THP CALIBRATED',b'MARK THP PAIRED'))
print('Goodix boot calls, SPI, RPMh, IRQ, IOHIDFamily, coordinate ranges and calibration markers OK')
