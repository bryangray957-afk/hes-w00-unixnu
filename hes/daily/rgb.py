# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Match the HES RGB registry and the .117 ADSP client, independently of ALS."""
import hashlib, json, struct
from pathlib import Path

stock=Path(__file__).resolve().parents[2]/'private/hes-android/stock-117'
source='HES_honor_rgb_light.json'
impl='vendor.honor.hardware.light.impl.so'
sns='libsnsapi.so'
def libraries():
    v=stock/'tree/vendor/lib64'
    def read(name,digest):
        data=(v/name).read_bytes()
        assert hashlib.sha256(data).hexdigest()==digest,name
        return data
    hal=read(impl,'852edd75e8f529495e3cb21a2b0319dfbb3778c4d61a7e2e078a6bf86612993e')
    pb=read(sns,'da6d8c9e49b2b7a06cffbdbad0cef7be27b94ff0e556ffa62edb2c4f1d2193c3')
    qsh=read('libqsh.so','4a1c50a7687bbf3710e2b9984a05911f04a3420816f07ef9faf6feefd48ffabc')
    # Match the .117 discovery sequence as well as the payload. Both
    # suspend configurations put one at +0x2c and zero at +0x28.
    def insns(image,*pc):
        return tuple(struct.unpack_from('<I',image,v)[0] for v in pc)
    assert hal[0x8419:0x8421]==b'registry' and hal[0x8431:0x8440]==b'honor_rgb_light'
    assert insns(hal,0x102a4,0x10324,0x1073c,0x11d74,0x11db8,0x11dbc)==(
        0x10fc0ba1,0x10fc0861,0x52800022,0xb900281f,0x52800029,0xb9002d09)
    assert insns(qsh,0x9524,0x952c,0x9558,0x97d4,0x9848,0x9858)==(
        0x52800029,0x3901c3e9,0x3901c7e9,0xb9002aff,0x52800029,0xb9002ea9)
    assert insns(pb,0x1676ec,0x167724,0x16b830,0x16b8b0)==(
        0x39408288,0x39408688,0xb9802c08,0xb980280a)
    # SNS_CLIENT_RESP_V01 IDL: transport status, client id and service result.
    assert pb[0x9c221:0x9c22e]==bytes.fromhex('02 07 00 00 01 48 10 03 10 c4 11 02 1c')
    # Protobuf ids are scoped to the source. A sensor's physical configuration
    # is not a second SUID lookup even though the numeric id is the same.
    for off,label,value in (
        (0x254418,'SNS_STD_SENSOR_MSGID_SNS_STD_SENSOR_EVENT',1025),
        (0x254430,'SNS_STD_SENSOR_MSGID_SNS_STD_SENSOR_PHYSICAL_CONFIG_EVENT',768),
        (0x2555b8,'SNS_SUID_MSGID_SNS_SUID_EVENT',768),
        (0x2554f8,'SNS_STD_MSGID_SNS_STD_ATTR_EVENT',128),
        (0x255570,'SNS_STD_MSGID_SNS_STD_FLUSH_EVENT',129),
        (0x255558,'SNS_STD_MSGID_SNS_STD_ERROR_EVENT',130),
        (0x2555a0,'SNS_STD_MSGID_SNS_STD_RESAMPLER_CONFIG_EVENT',133),
        (0x255618,'SNS_CLIENT_DELIVERY_WAKEUP',0),
        (0x2553a8,'SNS_STD_CLIENT_PROCESSOR_APSS',1)):
        start,n,actual=struct.unpack_from('<QQI',pb,off)
        assert pb[start:start+n]==label.encode() and actual==value,label
    # .117 QcomAdapter::init sets 6 application lights, id 1000+ordinal,
    # type 10 and minimum update period 33 ms. No backlight IDs here.
    def imm(pc):
        instruction,=struct.unpack_from('<I',hal,pc)
        assert instruction&0xffe00000==0x52800000
        return instruction>>5&65535
    assert imm(0x10378)==33 and imm(0x1038c)==10
    assert struct.unpack_from('<I',hal,0x103c0)[0]>>10&4095==1000
    assert struct.unpack_from('<I',hal,0x103b4)[0]>>10&4095==6
    assert imm(0x12270)==4 and imm(0x13260)==5
    assert struct.unpack_from('<III',hal,0x8448)==(0x515,0x518,0x519)
    # libsnsapi's lite protobuf name/number entries are 24 bytes each.
    def enums(offset,n):
        result={}
        for i in range(n):
            p,k,v=struct.unpack_from('<QQI',pb,offset+24*i)
            name=pb[p:p+k].decode()
            assert name.startswith('SNS_HONOR_RGB_LIGHT_')
            result[name[20:]]=v
        return result
    ids=enums(0x257058,7)
    assert tuple(ids['MSGID_'+key] for key in
        ('SET_LIGHT_STATE','GET_LIGHTS','GET_LIGHTS_RESULTS','SET_LIGHT_EFFECTS'))==(0x515,0x516,0x517,0x518)
    assert enums(0x257190,12)['TYPE_APPLICATION']==10
    assert enums(0x2572b0,2)=={'INTERPOLATION_NONE':0,'INTERPOLATION_LINEAR':1}
    return hal,pb

def registry(project,cache):
    libraries()
    raw=stock/'tree/vendor/etc/sensors/config'/source
    cfg=json.loads(raw.read_text())
    assert cfg['config']==dict(hw_platform=['QRD'],platform_family=['160'],platform_subtype=['HES'])
    assert cfg['honor_rgb_light']['owner']==cfg['honor_rgb_light_platform']['owner']=='honor_rgb_light'
    bus=cfg['honor_rgb_light_platform']['.config']
    assert [int(bus[k]['data']) for k in ('bus_type','bus_instance','qup_instance','slave_config',
        'min_bus_speed_khz','max_bus_speed_khz','dri_irq_num','num_rail')]==[0,2,2,106,400,400,120,2]
    assert bus['vdd_rail']['data']==bus['vddio_rail']['data']=='L1B_E0'
    groups=project(source,cfg)
    assert len(groups)==4 and {k for k in cache if k.startswith(source+'.')}==set(groups)
    assert all(json.loads(v)==json.loads(cache[k]) for k,v in groups.items())
    return {k:cache[k] for k in groups}
