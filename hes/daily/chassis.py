# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Only accept the HES .117 PMICs, physical routes, polarity and thermal bounds."""
from hashlib import sha256
from pathlib import Path
import subprocess
private=Path(__file__).resolve().parents[2]/'private'
stock=private/'hes-android/stock-117'
modules={
    'hn_shell_temp':'939e176bc14e49f1a891126f0e0e0116b1524a1447d656950d9c6ff28b62b217',
    'leds-qcom-lpg':'6a83222f385b1b416219c9266e28efddfe2a1d31d635f656767fc9efb375911d',
    'pinctrl-spmi-gpio':'a8e908e2eb133fbf34876af44ef6671b41eaf83c93fef4a20239ce8c5ebf779f',
}
arb='/soc/arbiter@c400000'
b0=arb+'/spmi@c426000'
b1=arb+'/spmi@c437000'
pwm=b0+'/pmh0101@1'
fg=b0+'/pmh0110@3'
pwr=b1+'/qcom,pmih010x@7'
fan='/soc/thermal_fan'
feedback='/soc/fan_fg'
pin='/pinctrl@8800'
def wiring(dt):
    def check(node,**properties):
        # fdtget handles repeated node/property pairs in one invocation.
        for fmt,items in [('x',[(k,v) for k,v in properties.items() if not isinstance(v,str)]),
                          ('s',[(k,v) for k,v in properties.items() if isinstance(v,str)])]:
            if not items:continue
            args=[part for k,_ in items for part in (node,k.replace('_','-'))]
            rows=subprocess.check_output(['fdtget','-t',fmt,dt,*args],text=True).splitlines()
            if len(rows)!=len(items):raise ValueError(node)
            for (name,value),line in zip(items,rows):
                if fmt=='x':
                    line=tuple(int(x,16) for x in line.split())
                    if type(value)==int:value=(value,)
                if line!=value:raise ValueError((dt.name,node,name,line,value))
    check(arb,compatible='qcom,canoe-spmi-pmic-arb',reg=(0,0xc400000,0,0x3000,0,0xc900000,0,0x400000,
          0,0xc4c0000,0,0x400000,0,0xc403000,0,0x8000),**{'qcom,ee':0})
    check(b0,phandle=0x75,reg=(0,0xc426000,0,0x4000,0,0xc8c0000,0,0x10000,0,0xc42a000,0,0x8000))
    # The PMK8850 on HES has no SDAM time-offset cell and no permission
    # to set the RTC. The only usable offset is the stock SMEM value.
    rtc=b0+'/pmk8850@0/rtc@6100'
    check(rtc,compatible='qcom,pmk8350-rtc',reg=(0x6100,0x6200))
    if set(subprocess.check_output(['fdtget','-p',dt,rtc],text=True).split())!={
            'compatible','reg','reg-names','interrupts','phandle'}:
        raise ValueError('RTC binding changed')
    check('/reserved-memory/smem_region@81d00000',compatible='qcom,smem',
          reg=(0,0x81d00000,0,0x200000),no_map=())
    check(b1,reg=(0,0xc437000,0,0x4000,0,0xc8d0000,0,0x10000,0,0xc43b000,0,0x8000))
    for name,sid,handle in [(pwm,1,0x507),(fg,3,0x516),(pwr,7,0x527)]:
        check(name,reg=(sid,0),compatible='qcom,spmi-pmic')
        check(name+pin,reg=0x8800,phandle=handle)
    check(pwm+'/pwms@eb00',compatible='qcom,pm8350c-pwm',phandle=0x80e)
    rail='/soc/rsc@18900000/drv@2/rpmh-regulator-l1b-e0'
    check(rail,compatible='qcom,rpmh-vrm-regulator',**{
        'qcom,resource-name':'L1B_E0','qcom,regulator-type':'pmic7-ldo',
        'qcom,supported-modes':(2,3)})
    check(rail+'/regulator-pmh0101-l1',regulator_name='pmh0101_l1',
          regulator_min_microvolt=1800000,regulator_max_microvolt=1800000,
          **{'qcom,init-voltage':1800000,'qcom,init-mode':3,'qcom,set':3})
    check(fan,compatible='honor-fan',pwm_fan_state_positive=(),pwms=(0x80e,3,40000,0),
          pinctrl_0=0x80f,pwm_gpios=(0x507,9,0),gpio_control_ldo=(),power_gpios=(0x527,11,0),
          fan_rpm_upper_bound=20000,fan_rpm_lower_bound=5300,fan_max_rpm=13000,
          fan_min_pwm=20,fan_min_rpm=5800,fan_detect_rpm=7000,err_margin=250)
    check(feedback,compatible='honor-fanfg',pinctrl_0=0x810,interrupt_parent=0x75,
          **{'fg,irq-gpio':(0x516,10,0)})
    drive={'qcom,drive-strength':2,'input-disable':(),'output-enable':(),'power-source':1}
    check(pwm+pin+'/pmh0101-pwm-ctrl-default',pins='gpio9',function='func1',
          bias_disable=(),phandle=0x80f,**drive)
    check(pwr+pin+'/fan-gpio-control',pins='gpio11',function='normal',output_low=(),**drive)
    # PMH0110 GPIO10 is also named in an unused paired display preset.
    # The actual HES panel's only two named states use TLMM 86 for TE.
    check(fg+pin,phandle=0x516)
    check('/soc/qcom,dsi-display-primary',status='ok',pinctrl_names='panel_active panel_suspend',
          pinctrl_0=(0x923,0x924),pinctrl_1=(0x925,0x926),
          **{'qcom,platform-te-gpio':(0x34,86,0)})
    check('/soc/qcom,dsi-display-primary0',status='disabled')
    check(fg+pin+'/sde-mdp-vsync-p-1p8-active-state',pins='gpio10',function='paired',
          input_enable=(),output_disable=(),phandle=0x92a)
    check(fg+pin+'/fan_fg/fan_fg_default',pins='gpio10',function='normal',bias_pull_up=(),
          input_enable=(),power_source=1,phandle=0x810,**{'qcom,pull-up-strength':0})
    check(fg+pin+'/light_en_output_high_default',pins='gpio11',function='normal',
          bias_disable=(),output_enable=(),input_disable=(),output_high=(),power_source=1)
    check(fg+pin+'/light_en_hog',gpio_hog=(),gpios=(11,0),output_high=(),line_name='light_en')
def verify():
    import os
    if os.getenv('HES_PUBLIC_CI')=='1':
        return
    pmic=stock/'tree/vendor_boot_a/lib/modules/rpmh-regulator.ko'
    if sha256(pmic.read_bytes()).hexdigest()!='a58dab8cb01fe6abdb3fa410eb49a5b573bd461bf7ad5a7573446ba917c8f987':
        raise ValueError('HES PMIC7 LDO mode mapping changed')
    for key,h in modules.items():
        if sha256((stock/'tree/vendor_dlkm/lib/modules'/(key+'.ko')).read_bytes()).hexdigest()!=h:
            raise ValueError('Unverified HES thermal or GPIO driver '+key)
    rtc=stock/'tree/vendor_boot_a/lib/modules/rtc-pm8xxx.ko'
    if sha256(rtc.read_bytes()).hexdigest()!='2362264df3fb3fd0d4373810552540818886d6027b726338a49c7319d2057d52':
        raise ValueError('HES RTC driver changed')
    bound=(stock/'bindings.txt').read_text()
    for device,driver in [('c426000.spmi:pmk8850@0:rtc@6100','rtc-pm8xxx'),
                          ('soc:thermal_fan','honor-fan'),('soc:fan_fg','honor-fanfg'),
                          ('c426000.spmi:pmh0101@1:pwms@eb00','qcom-spmi-lpg')]:
        if not any('/'+device+' ' in row and '/drivers/'+driver+' ' in row for row in bound.splitlines()):
            raise ValueError('HES original binding '+device)
    for name in ('live.dtb','running.dtb'):wiring(private/name)
if __name__=='__main__':verify()
