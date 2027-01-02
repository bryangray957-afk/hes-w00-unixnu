"""Iceland SOCCP transport and the HES-W00 .117 gauge protocol."""
import hashlib
import os
from pathlib import Path
import re
import struct
import subprocess

def verify_qbg():
    """Only the single internal gauge on this HES-W00 has this wire layout."""
    private=Path(__file__).resolve().parents[2]/'private'
    modules=private/'hes-android/stock-117/tree/vendor_dlkm/lib/modules'
    for name,digest in {
        'honor_battery_model.ko':'740a75f9a03f4551f3ae889936f32e855fed4c9696135f64b9133ddf8655f2a1',
        'honor_coul_cali_inf.ko':'e95de7380f717f7d134a9251f89df8f3d4db88101865db987f670a2d7f7bf8cf',
        'power_common.ko':'ad64c15e80403a7688a9dfbe4666619041105200afc4da95a1dda9ecb1ba0f26',
        'qti_battery_charger.ko':'3cb2b62ad68474d7c6cbb481a6916555e1d0d6d63778a48a0dc4ccb4d5905514',
        'honor_oem_glink.ko':'4d5804d28c73214a44b2e397dce9c4a14dd53333c75ed404b9f81c39addf1a97',
        'adsp_fuelgauge_mod.ko':'36c1d693fe55532a16770c61f1e359f80999b6111b45526d703eb6e4be88d1de',
        'adsp_battery.ko':'d8a9cfa31d67def80d0cd7cde9e8ac9e5d4e776733acdbfbaad67259c3d3cc34'
    }.items():
        if hashlib.sha256((modules/name).read_bytes()).hexdigest()!=digest:
            raise ValueError('HES .117 gauge module changed '+name)
    def read(flag,node,*args):
        return subprocess.check_output(['fdtget',flag,private/'live.dtb',node,*args],text=True).strip()
    def check(node,values,exact=False):
        if exact and set(read('-p',node).split())!=set(values):
            raise ValueError('HES .117 gauge properties changed '+node)
        for key,want in values.items():
            if want is None:continue
            got=read('-tu' if type(want) is int else '-ts',node,key)
            if got!=str(want):
                raise ValueError('HES .117 gauge mismatch '+node+' '+key)
    check('/rootparam',{'qcom,product_name':'HES-W00'})
    check('/adsp_fuelgauge',dict(phandle=None,compatible='honor,adsp_fuelgauge',
                                 status='ok',fg_ic_cnt=1,batt_type=0),True)
    check('/adsp_fuelgauge/base_cfg0',dict(i2c_inst='noic',qbg_en=1,role=0,status='ok'),True)
    check('/battery_model',dict(design_fcc=10000,battery_number=1,soccp_en=1,
                                bat_id_table='BXCZGA_10000_4530 426070 626070'))

    check('/adsp_battery',dict(is_support_aux_fg=0, last_cap_en=0))
    check('/adsp_battery/battery_ui_capacity',dict(status='disabled'))
    check('/adsp_battery/battery_fault',dict(status='disabled'))
    node='/adsp_fuelgauge/qbg_0'
    check(node,dict(status='ok',ibatt_full=450,vbatt_full=4525,ntc_compensation_is=1,
                    fcc_check_is=1,bat_thm_gnd_sel=1,honor_qbg_thermistor=0,
                    gnd_compensate_r=105,ntc_series_r=1500,
                    multi_bat_ntc_temp_comp_table='BXCZGA_10000_4530 ntc_temp_comp_0'))
    def cali(blob):
        args=subprocess.check_output(['fdtget','-ts',blob,'/chosen','bootargs'],text=True).split()
        msg,=[s.split('=',1)[1] for s in args if s.startswith('power_common.pow_msg=')]
        def values(name,count):
            raw,=[x.split(':',1)[1] for x in msg.split(';') if x.startswith(name+':')]
            vals=raw.split(',')
            if len(vals)!=count or not all(re.fullmatch(r'(?:0x)?[0-9A-Fa-f]{1,8}',v) for v in vals):
                raise ValueError('Invalid .117 power parameter '+name)
            return tuple(int(v,16) for v in vals)
        return values('fg_cali',8), values('fg_reg',2)
    # Only copy this tablet's boot-time inputs. Never substitute a profile
    # from another unit or fall back to a made-up calibration.
    saved=cali(private/'live.dtb')
    if saved!=cali(private/'running.dtb'):
        raise ValueError('Factory gauge parameters disagree across HES snapshots')
    gains,regs=saved
    gain=next((gains[i] for i in (4,0) if 752000<=gains[i]<=1246000),None)
    if gain is None or not all(0<v<=65535 for v in regs):
        raise ValueError('Missing HES factory gauge inputs')
    model_name=read('-ts','/battery_model','bat_id_table').split()[0]
    brand,mah,mv=model_name.split('_')
    model=struct.pack('<3I32sI',int(mv),int(mah),0,brand.encode(),0)
    def table(key,count):
        result=[int(v) for v in read('-ts',node,key).split()]
        if len(result)!=count:
            raise ValueError('Unexpected HES QBG table length '+key)
        return result
    ntc=table('ntc_temp_comp_0',20)
    fcc=table('fcc_para',75)
    # .117 qbg_parse_para. Both the unused half of the NTC table and the
    # optional correction fields absent from this DT are zero-initialised.
    q=bytearray(560)
    struct.pack_into('<I32sI',q,0,0,model_name.encode(),1)
    struct.pack_into('<20i',q,0x28,*ntc)
    struct.pack_into('<3I',q,0xc8,gain,*regs)
    struct.pack_into('<2I',q,0xd4,450,4525)
    struct.pack_into('<4I',q,0xe8,0,105,1500,1)
    struct.pack_into('<I75i',q,0x100,1,*fcc)
    # Pinned to a replay of the stock module. Exclude all unit-specific words.
    if hashlib.sha256(q[:0xc8]+q[0xd4:]).hexdigest()!=(
            'f041a45ad9b3cfa4de3fb0a60e4ccfae733183b15ace555806a26301fea661ee'):
        raise ValueError('HES gauge profile differs from .117')
    def packet(op,key,data,area):
        return struct.pack('<4I',0x800e,1,op,key)+data.ljust(area,b'\0')+struct.pack('<I',len(data))
    return packet(0x10001,3,model,512),packet(0x10003,0,bytes(q),8000)

def qbg_source():
    # Keep the 8020-byte message off the kernel stack. The receive intent
    # stays small since the response is a 16-byte status only.
    def words(name,packet):
        vals=struct.unpack('<%dI'%(len(packet)//4),packet)
        return 'alignas(8) static const uint32_t '+name+'[]={'+','.join(map(str,vals))+'};'
    model,profile=verify_qbg()
    return words('hesBatteryModel',model)+'\n'+words('hesQbgProfile',profile)

def compose(qbg=False,usb=False):
    here=Path(__file__).resolve().parent
    ref=(here.parents[1]/'iceland/package/power/IcelandBatteryProbe.cpp').read_text()
    def take(start,end):
        assert ref.count(start)==1, start
        i=ref.index(start)
        return ref[i:ref.index(end,i+len(start))]
    inc=(here/'HesBattery.inc').read_text()
    def insert(name,src):
        nonlocal inc
        key='// @'+name
        assert inc.count(key)==1
        inc=inc.replace(key,src)
    insert('headers',take('#include <IOKit/IOLib.h>','void iceland_power_log')+'}')
    insert('map',take('constexpr uint64_t kSmemBase','// Standard Qualcomm')+
           take('struct Win { IOMemoryMap','}  // namespace'))
    insert('properties',take('    void setNum(const char *key, int64_t value)', '    void setStr('))
    insert('doorbell',take('uint64_t nowMs() {','void enqueueUcsi('))
    init=take('    c->smem = { c->smemW.va, (uint32_t)kSmemSize };','    uint32_t lastPublishedResp')
    init=init[:init.index('    iceland_power_log(')]+init[init.index('    bool glinkOk'):]
    init=init.replace('if (szDesc < 16u &&','if ((szDesc < 16u || szTx < 64u) &&')
    init=init.replace('if (szDesc >= 16u && szTx >= 64u)', 'if (szDesc >= 16u && !(offDesc & 3u) && szTx >= 64u)')
    insert('connect',init)
    # Do not import voltage/current control, OTG commands or a synthetic AC fallback.
    public_ci=os.getenv('HES_PUBLIC_CI')=='1'
    if qbg and public_ci:
        insert('packets',
               'extern "C" {\n'
               'extern uint32_t hesBatteryModel[133];\n'
               'extern uint32_t hesQbgProfile[2005];\n'
               'extern uint32_t hesQbgLoaded;\n'
               'alignas(8) uint32_t hesBatteryModel[133] = {};\n'
               'alignas(8) uint32_t hesQbgProfile[2005] = {};\n'
               'uint32_t hesQbgLoaded = 0;\n'
               '}\n')
        inc='#define HES_PUBLIC_CI_QBG_RUNTIME 1\n'+inc
    else:
        insert('packets',qbg_source() if qbg else '')
    if qbg:
        inc='#define HES_HONOR_QBG 1\n'+inc
    if usb:
        inc='#define HES_TYPEC 1\n#define HES_FAST_CHARGE 1\n'+inc
    assert 'qcom_glink_send(&glink,ch,port.packet,port.bytes)' in inc
    assert 'qcom_glink_send(&glink,ch,alt.packet,alt.bytes)' in inc
    assert inc.count('qcom_glink_send(')==7 and 'PMIC_RTR_SOCCP_APPS' in inc
    assert 'qcom_glink_send(&c->glink,c->ch,&hello,sizeof hello)' in inc
    assert 'qcom_glink_send(&c->glink,c->ch,&p,size)' in inc
    assert 'qcom_glink_send(&c->glink,c->ch,packet,bytes)' in inc
    assert not any(x in inc for x in ('SuperVooc','battmgr_oem','ucsi_', 'iceland_power_log'))
    return inc
