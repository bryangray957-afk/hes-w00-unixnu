# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Generate HES-W00 USB3 PHY input only for the daily native USB consumer."""
from hashlib import sha256
from pathlib import Path
import struct
import subprocess

here=Path(__file__).resolve().parent
root=here.parents[1]
qmp='/soc/ssphy@88e8000'
wrapper='/soc/ssusb@a600000'
core=wrapper+'/dwc3@a600000'

def params(dt):
    def prop(path,key,kind='x'):
        b=subprocess.check_output(['fdtget','-t',kind,str(dt),path,key],text=True)
        return b.strip() if kind=='s' else [int(x,16) for x in b.split()]
    def check(path,key,value):
        if prop(path,key,'s' if isinstance(value,str) else 'x')!=value:
            raise ValueError('HES USB .117 profile changed '+path+' '+key)
    check(qmp,'compatible','qcom,usb-ssphy-qmp-dp-combo')
    check(qmp,'reg',[0,0x88e8000,0,0x3000])
    check(qmp,'power-domains',[0x4a,5])
    check(qmp,'resets',[0x4a,0x1b,0x4a,0x1d])
    check(qmp,'clocks',[0x4a,0xb3,0x4a,0xb6,0x4a,0xb7,0x52,0x38,0,0x59,3,0x4a,0xb5])
    check(qmp,'qcom,qmp-phy-reg-offset',
          [0x1e14,0x2108,0x2114,0x1e40,0x1e00,0x1e44,0xffff,8,4,0x1c,0,0x10,0x2000])
    check(wrapper,'gpios',[0x34,60,0])
    check(wrapper,'pinctrl-0',[0x472])
    check(wrapper,'qcom,wcd_usbss',[0x635])
    i2c='/soc/qcom,qupv3_1_geni_se@ac0000/i2c@a8c000'
    wcd=i2c+'/wcd939x_i2c@e'
    check(i2c,'compatible','qcom,i2c-geni')
    check(i2c,'reg',[0xa8c000,0x4000])
    check(i2c,'clocks',[0x4a,0x57])
    check(i2c,'qcom,shared',[])
    check(i2c,'pinctrl-0',[0x2d5,0x2d6])
    check(i2c,'status','ok')
    check(wcd,'compatible','qcom,wcd939x-i2c')
    check(wcd,'status','ok')
    check(wcd,'reg',[0xe])
    check(wcd,'phandle',[0x635])
    check(wcd,'wcd-dpdm-ctr',[])
    check(wcd,'wcd-usb-sbu-compliance',[])
    check(wcd,'vdd-usb-cp-supply',[0x77])
    check(wcd,'vdd-l5b-supply',[0x78])
    check(wcd,'mode-switch',[])
    sleep='/soc/pinctrl@f000000/qupv3_se3_i2c_pins/qupv3_se3_i2c_sleep'
    check(i2c,'pinctrl-1',[0x2d7])
    check(sleep,'phandle',[0x2d7])
    check(sleep+'/mux','pins','gpio44 gpio45')
    check(sleep+'/mux','function','gpio')
    for i,line in enumerate(('sda','scl')):
        pin='/soc/pinctrl@f000000/qupv3_se3_i2c_pins/qupv3_se3_i2c_'+line+'_active'
        check(pin,'phandle',[0x2d5+i])
        check(pin+'/mux','pins','gpio'+str(44+i))
        check(pin+'/mux','function','qup1_se3_l'+str(i))
        check(pin+'/config','drive-strength',[2])
        check(pin+'/config','bias-pull-up',[])
        check(pin+'/config','qcom,i2c_pull',[])
    check(wrapper,'reg',[0,0xa600000,0,0x100000,0,0x1fc6000,0,4])
    check(core,'reg',[0,0xa600000,0,0xd93c])
    check(core,'reg',[0,0xa600000,0,0xd93c])
    for flag in ('disable-clk-gating','dis_u2_susphy_quirk','dis_u3_susphy_quirk',
                 'usb2-lpm-disable','is-utmi-l1-suspend'):
        check(core,'snps,'+flag,[])
    check(core,'dr_mode','otg')
    check(core,'usb-role-switch',[])
    check(core,'maximum-speed','super-speed-plus')
    check(core,'iommus',[0x22,0x40,0])
    check(core,'dma-coherent',[])
    check(core,'interrupts',[0,0x85,4])
    check(core,'num-hc-interrupters',[0,3])
    check('/soc/pmic-glink/ucsi-glink','compatible','qcom,ucsi-glink')
    check('/adsp_usb','status','ok')
    check('/soc/qcom,qupv3_1_geni_se@ac0000/i2c@a94000/redriver@1c','status','disabled')
    vals=prop(qmp,'qcom,qmp-phy-init-seq')
    if len(vals)!=332 or sha256(struct.pack('>332I',*vals)).hexdigest()!=(
        'a6c090c95db3f5bbd0689b8762887fbc7b59e176939fa92e3d87bb4b67e3877c'):
        raise ValueError('HES .117 USB3 QMP tuning changed')
    seq=list(zip(vals[::2],vals[1::2]))
    if any(off&3 or not 0x1000<=off<=0x2144 or val>255 for off,val in seq):
        raise ValueError('invalid HES USB3 register pair')
    rep='/soc/arbiter@c400000/spmi@c437000/qcom,pmih010x@7/eusb2-repeater@fd00'
    check(rep,'compatible','qcom,pmic-eusb2-repeater')
    check(rep,'phandle',[0x528])
    check('/soc/hsphy@88e3000','usb-repeater',[0x528])
    check(rep,'qcom,param-override-seq',[1,80,10,81,5,82,6,83,3,84,3,85,0,86,6,87,2,88,2,89])
    host=prop(rep,'qcom,host-param-override-seq')
    if host!=[1,80,9,81,5,82,6,83,3,84,3,85,0,86,7,87,2,88,3,89]:
        raise ValueError('unexpected HES OTG repeater')
    return seq,host[::2]

def table():
    import os
    if os.getenv('HES_PUBLIC_CI')=='1':
        # Empty writable slot: runtime loader must populate from /private/var/firmware/usb-qmp.bin
        # before SuperSpeed QMP training is allowed (never write zeroed pairs).
        return ('// HES-W00 public CI runtime QMP slot (loaded before SS training)\n'
                'extern "C" {\n'
                'extern unsigned short hes_usb_qmp_table[166][2];\n'
                'extern bool hes_usb_qmp_loaded;\n'
                'extern const unsigned char hes_usb_repeater_host[10];\n'
                'unsigned short hes_usb_qmp_table[166][2]={};\n'
                'bool hes_usb_qmp_loaded=false;\n'
                'const unsigned char hes_usb_repeater_host[10]={1,9,5,6,3,3,0,7,2,3};\n'
                '}\n')
    live,running=(params(root/'private'/name) for name in ('live.dtb','running.dtb'))
    if live!=running:raise ValueError('inconsistent HES QMP tuning')
    pairs,host=live
    return ('// HES-W00 .117, qcom,qmp-phy-init-seq\n'
            'extern "C" const unsigned short hes_usb_qmp_table[166][2]={\n'+
            ''.join('    {0x%04x,0x%02x},\n'%item for item in pairs)+'};\n'
            'extern "C" const unsigned char hes_usb_repeater_host[10]={'+
            ','.join(map(str,host))+'};\n')

if __name__=='__main__':
    print(table(),end='')
