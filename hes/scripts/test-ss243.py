"""Check the BC register window against the live HES device tree."""
import subprocess
def get(prop,mode='x'):
    raw=subprocess.check_output(['fdtget','-t',mode,'private/live.dtb','/soc/ssphy@88e8000',prop],text=True)
    return raw.strip() if mode=='s' else [int(x,16) for x in raw.split()]
assert get('compatible','s')=='qcom,usb-ssphy-qmp-dp-combo'
assert get('reg')==[0,0x88e8000,0,0x3000]
assert get('power-domains')==[0x4a,5]
assert get('clock-names','s').split()==['aux_clk','pipe_clk','pipe_clk_mux','pipe_clk_ext_src',
                                         'ref_clk_src','ref_clk','com_aux_clk']
off=get('qcom,qmp-phy-reg-offset')
assert [off[i] for i in (0,3,4,5)]==[0x1e14,0x1e40,0x1e00,0x1e44]
print('D243 BC HES live.dtb combo PHY, clocks and PCS page verified')
assert [off[i] for i in (10,8,7,9)]==[0,4,8,0x1c]
print('D243 BD HES common PHY mode, reset, power and override offsets verified')

def prop(node,key):
    return [int(x,16) for x in subprocess.check_output(
        ['fdtget','-tx','private/live.dtb','/soc/'+node,key],text=True).split()]
clock='clock-controller@1fd5044'
assert prop(clock,'reg')==[0,0x1fd5044,0,0x1c]
assert prop(clock,'phandle')==[0x59]
assert prop('hsphy@88e3000','clocks')[-2:]==[0x59,2]
assert get('clocks')[-4:-2]==[0x59,3]
assert prop('hsphy@88e3000','reg')[:8]==[0,0x88e3000,0,0x29c,0,0x88e2000,0,4]
assert prop('ssusb@a600000','reg')[:4]==[0,0xa600000,0,0x100000]
assert prop('ssusb@a600000/dwc3@a600000','reg')==[0,0xa600000,0,0xd93c]
print("D243 BF HES live.dtb TCSR refs, M31, EUD, wrapper and DWC3 link windows verified")
