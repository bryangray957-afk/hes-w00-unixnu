"""Bind the pair to this tablet's .117 SE22, AVDD-independent reset lines
and volatile Awinic waveform table. Never use another tablet's RAM image."""
from pathlib import Path
from hashlib import sha256
import struct
import subprocess
import xml.etree.ElementTree as ET

private=Path(__file__).resolve().parents[2]/'private'
stock=private/'hes-android/stock-117/tree'
base='/soc/qcom,qupv3_4_geni_se@1ac0000/i2c@1a8c000'
pinctrl='/soc/pinctrl@f000000'
wave=stock/'odm/etc/firmware/haptic_ram.bin'
digests={
    wave:'0b46d305e6f6418d42a2c0ba7fa16761295dbc843b115e02f6a97e2e547d1ba1',
    stock/'vendor_dlkm/lib/modules/aw_haptic_hv_double.ko':'07c604331d97972b28e76541f59eeaea7e51fc154b41d04ee2b8f3da032ff6aa',
    stock/'vendor_boot_a/lib/modules/gcc-canoe.ko':'34bce05f68155474d547dbf69f87fba4ab6b293ec054e4d2fbbc5c31fa6e9eb4',
    stock/'vendor_boot_a/lib/modules/pinctrl-canoe.ko':'efe98f03e5f48e2718f560137eaf197a42113562618355be0ba3892eddb61b94',
    stock/'vendor_boot_a/lib/modules/i2c-msm-geni.ko':'9dd05943d31f1d8b15ee008d2e1210e982f59de3caac5451812d1ce24ec5ace0',
}
def check_ram(d):
    if len(d)!=1102:raise ValueError('HES waveform data length')
    checksum,start,rate,*ranges=struct.unpack('>HHB8H',d[:21])
    if (sum(d[2:])&0xffff)!=checksum or start!=0x800 or rate!=1:raise ValueError('HES waveform header')
    cursor=start+17
    for a,b in zip(ranges[::2],ranges[1::2]):
        if a!=cursor or not 0<b-a<480:raise ValueError('HES waveform bounds')
        cursor=b+1
    if cursor!=start+len(d)-4:raise ValueError('HES waveform table')
    return d[4:]

def board():
    for file,digest in digests.items():
        if sha256(file.read_bytes()).hexdigest()!=digest:raise ValueError('Unexpected HES input '+file.name)
    vibration=ET.parse(stock/'odm/etc/vibrator/awinic/vibrator_desc_x_aac_651724.xml').find('VIBRATOR')
    assert vibration.get('SAMPLE_RATE')=='24000' and vibration.get('MIN_INTERVAL_MS')=='12'
    assert vibration.get('EXTERNAL_DRIVE')=='false'
    binding=(stock.parent/'bindings.txt').read_text().splitlines()
    for dt in (private/'live.dtb',private/'running.dtb'):
        def get(n,key,fmt='s'):
            return subprocess.check_output(['fdtget','-t'+fmt,dt,n,key],text=True).strip()
        def cells(n,key):
            return [int(k) for k in get(n,key,'u').split()]
        pin=cells(pinctrl,'phandle')[0]
        assert get(base,'status') in ('ok','okay')
        assert cells(base,'reg')==[0x1a8c000,0x4000] and cells(base,'clocks')[1]==0x86
        assert cells(base,'qcom,clk-freq-out')==[1000000]
        for i,(name,gpio,fn) in enumerate((('sda',121,'qup4_se3_l0'),('scl',84,'qup4_se3_l1'))):
            p=pinctrl+'/qupv3_se22_i2c_pins/qupv3_se22_i2c_'+name+'_active'
            assert cells(base,'pinctrl-0')[i]==cells(p,'phandle')[0]
            assert get(p+'/mux','pins')=='gpio'+str(gpio) and get(p+'/mux','function')==fn
            assert cells(p+'/config','drive-strength')==[4]
            assert not get(p+'/config','qcom,i2c_pull') and not get(p+'/config','bias-pull-up')
        for side,addr,rst,irq in (('r',0x5a,216,99),('l',0x5b,215,95)):
            n=base+f'/haptic_hv_{side}@{addr:02X}'
            assert get(n,'compatible')=='awinic,haptic_hv_double_'+side
            assert cells(n,'reg')==[addr] and cells(n,'f0_pre')==[1700]
            # The .117 parser reads exactly one byte, not a BE32 cell.
            assert get(n,'aw8693x_gain_bypass','bx')=='1'
            assert cells(n,'reset-gpio')==[pin,rst,0] and cells(n,'irq-gpio')==[pin,irq,0]
            assert any(f'/22-{addr:04x} ' in t and '/drivers/haptic_hv_double ' in t for t in binding)
    return check_ram(wave.read_bytes())

def generate(dest):
    import os
    if os.getenv('HES_PUBLIC_CI')=='1':
        (dest/'HesHapticWave.h').write_text(
            '#pragma once\n'
            '#include <stdint.h>\n'
            '#define HES_PUBLIC_CI_WAVE_RUNTIME 1\n'
            '#ifdef __cplusplus\n'
            'extern "C" {\n'
            '#endif\n'
            'extern uint8_t hesAwWave[1098];\n'
            'extern uint32_t hesAwWaveLoaded;\n'
            '#ifdef __cplusplus\n'
            '}\n'
            '#endif\n')
        return
    data=board()
    (dest/'HesHapticWave.h').write_text('#pragma once\n#include <stdint.h>\n'
        'static constexpr uint8_t hesAwWave[]={'+','.join(map(str,data))+'};\n')
if __name__=='__main__':
    print('HES .117 SE22 and dual AW8693x',len(board()),'RAM bytes, 24 kHz')
