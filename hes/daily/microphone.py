"""Select the HES .117 handset mic. Reuse the SoundWire transport only.

The stock PAL XML chooses the backend and ALSA controls, the live DT links
the slave, port, clocks, reset line, regulators and pins. This is a mono
input. The second analogue route and the headset have different muxes.
"""
from pathlib import Path
from hashlib import sha256
import os, subprocess
import xml.etree.ElementTree as ET

here=Path(__file__).resolve().parent
root=here.parents[1]
private=root/'private'
stock=private/'hes-android/stock-117/tree'
audio=stock/'vendor/etc/audio/sku_canoe'
modules=stock/'vendor_dlkm/lib/modules'
ref=root/'iceland/package/audio/IcelandMicHw.cpp'
mixer=audio/'mixer_paths_canoe_qrd.xml'
pal=audio/'resourcemanager_canoe_qrd.xml'
inputs={
    ref:'ecd240cdf1f8bb73dcbe8004f1b58be57386f6e74e4e77d8a319941c47e460d2',
    modules/'wcd939x_dlkm.ko':'036603b66aac6bba80f24597e946a1c7f3043baf91f730ca375343daf2a2ceb5',
    modules/'lpass_cdc_tx_macro_dlkm.ko':'935adbbb494f5500b5ff885993fb357f9ea0e10e0a4efe2ab644624ec58987df',
    mixer:'04678731112e75e531cf227b6ce523c807decaabc13cbe977693ab97ebc869a2',
    pal:'34803f5ee6d4b10e09a884e0d9830b0220632383b703225e8adc5b199d99e4df',
}

def enabled():
    return all(os.getenv(k)=='1' for k in ('HES_REUSE_M6','HES_BALDUR_DESKTOP','HES_ROOT_STAGE')) and os.getenv('HES_UFS_DATA')!='1'

def records(cells,width):
    assert len(cells)%width==0
    return list(zip(*[iter(cells)]*width))

def check_dt(dt):
    def get(node,key,fmt='s'):
        return subprocess.check_output(['fdtget','-t'+fmt,dt,node,key],text=True).strip()
    def u(node,key='phandle'):
        return list(map(int,get(node,key,'u').split()))
    def sym(name):
        return get('/__symbols__',name)
    spf='/soc/spf_core_platform'
    base=spf+'/lpass-cdc'
    c=base+'/wcd939x-codec'
    va=base+'/va-macro@7660000'
    master=va+'/va_swr_master'
    tx=master+'/wcd939x-tx-slave'
    assert get(c,'status') in ('ok','okay') and get(tx,'status') in ('ok','okay')
    assert u(c,'qcom,tx-slave')==u(tx) and u(tx,'reg')==[0xe,0x1170223]
    assert (2,0x22,1,0,0x32) in records(u(c,'qcom,tx_swr_ch_map'),5)
    assert (3,0x32,1) in records(u(master,'qcom,swr-port-mapping'),3)
    assert u(master,'swrm-io-base')==[0x7630000,0] and u(va,'reg')==[0x7660000,0]
    assert u(sym('tx_macro'),'reg')==[0x6ae0000,0]
    assert u(c,'qcom,cdc-micbias1-mv')==[2700] and u(c,'qcom,cdc-micbias3-mv')==[2700]
    for name,label,uv in [('tx','pmh0101_l15',1800000),('mic-bias','pmh0101_bob1',3296000)]:
        assert u(c,'cdc-vdd-'+name+'-supply')==u(sym(label))
        assert u(c,'qcom,cdc-vdd-'+name+'-voltage')==[uv,uv] and u(sym(label),'qcom,init-voltage')==[uv]
    pin=sym('wcd939x_reset_active')
    rst=spf+'/msm_cdc_pinctrl@32'
    assert u(c,'qcom,wcd-rst-gpio-node')==u(rst) and u(rst,'pinctrl-0')==u(pin)
    assert get(pin+'/mux','pins')=='gpio161' and get(pin+'/mux','function')=='gpio'
    assert u(pin+'/config','drive-strength')==[16] and u(pin+'/config','output-high')==u(pin+'/config','bias-pull-up')==[]
    lpi=sym('lpi_tlmm')
    group=spf+'/tx_swr_clk_data_pinctrl'
    assert u(lpi,'reg')==[0x7760000,0] and u(va,'qcom,va-swr-gpios')==u(group)
    pins=[]
    for lane,p in zip(('clk','data0','data1','data2'),(0,1,2,14)):
        n=lpi+'/swr_tx_'+lane+'_active'
        assert get(n+'/mux','pins')=='gpio'+str(p) and get(n+'/mux','function')=='func1'
        assert u(n+'/config','drive-strength')==[4] and u(n+'/config','slew-rate')==[1]
        assert u(n+'/config','bias-bus-hold' if p else 'bias-disable')==[]
        pins.extend(u(n))
    assert u(group,'pinctrl-0')==pins

def board():
    if os.getenv('HES_PUBLIC_CI')=='1':
        if sha256(ref.read_bytes()).hexdigest()!=inputs[ref]:
            raise ValueError('HES microphone input changed: '+ref.name)
        return
    for file,digest in inputs.items():
        if sha256(file.read_bytes()).hexdigest()!=digest:
            raise ValueError('HES microphone input changed: '+file.name)
    for dt in (private/'live.dtb',private/'running.dtb'):check_dt(dt)
    assert '/wcd939x-slave.e01170223 ' in (stock.parent/'bindings.txt').read_text()
    path,=[p for p in ET.parse(pal).iter('in-device') if p.findtext('id')=='PAL_DEVICE_IN_HANDSET_MIC']
    assert [path.findtext(k) for k in ('back_end_name','channels','samplerate','snd_device_name')]==[
        'CODEC_DMA-LPAIF_RXTX-TX-3','1','48000','handset-mic']
    tree=ET.parse(mixer)
    assert tree.find("path[@name='handset-mic']/path").get('name')=='amic1'
    assert {v.get('name'):v.get('value') for v in tree.findall("path[@name='amic1']/ctl")}=={
        'TX DEC2 MUX':'SWR_MIC','TX SMIC MUX2':'SWR_MIC4','TX_AIF1_CAP Mixer DEC2':'1',
        'ADC1 ChMap':'SWRM_TX2_CH1','ADC1 MUX':'CH1_AMIC1','TX0 MODE':'ADC_LP',
        'ADC1_MIXER Switch':'1','AMIC1_MIXER Switch':'1'}
    assert tree.find("ctl[@name='ADC1 Volume']").get('value')=='12'
    assert tree.find("ctl[@name='TX_DEC2 Volume']").get('value')=='84'

def hardware():
    board()
    text=ref.read_text()
    def once(old,new):
        nonlocal text
        assert text.count(old)==1,old
        text=text.replace(old,new)
    text=text[:text.index('// OnePlus')]+'''// HES-W00 .117 WCD939x TX, AMIC1 via SWR_MIC4 to DEC2, CODEC_DMA_TX_3.
#include "HesMicHw.h"
'''+text[text.index('#include <IOKit/'):]
    text=text.replace('iceland_mic_hw_','hes_mic_hw_').replace('iceland-mic:','hes-mic:')
    text=text[:text.index('struct RegWin {')]+'''// Keep one mapping per hardware block for the life of this built-in service.
// TLMM GPIO161 is a 4 KiB subwindow and can share a 16 KiB VM page.
struct RegWin { IOMemoryMap *map; uintptr_t va; };
bool mapWin(uint64_t pa,uint64_t sz,RegWin &w) {
    if(w.va)return true;
    const uint64_t mask=16383,delta=pa&mask;
    IODeviceMemory *mem=IODeviceMemory::withRange(pa-delta,(delta+sz+mask)&~mask);
    if(!mem)return false;
    w.map=mem->map(kIOMapAnywhere|kIOMapInhibitCache);
    mem->release();
    if(!w.map)return false;
    const uintptr_t v=w.map->getVirtualAddress();
    if(!v){w.map->release();w.map=nullptr;return false;}
    w.va=v+delta;
    return true;
}
'''+text[text.index('// Single-instruction'):]
    # DEC muxes have 8-byte strides. The TX paths and adaptive filter
    # controls have 128-byte strides. ADC1 itself stays on DP1 channel 1.
    for offset in (0x100,0x104,0x400,0x404,0x40c,0x418,0x42c,0x800):
        once('= 0x%03xu;'%offset,'= 0x%03xu;'%(offset+(0x10 if offset<0x400 else 0x100)))
    for old,new in [('kTxmAdcMux0','kTxmAdcMux2'),('kTxmTx0','kTxmTx2'),('DEC0','DEC2'),
                    ('SMIC MUX0','SMIC MUX2'),('SWR_MIC0','SWR_MIC4')]:
        text=text.replace(old,new)
    once('kMicMasterPort = 2u','kMicMasterPort = 3u')
    once('kMicLane       = 2u','kMicLane       = 1u')
    once('kMicSi         = 1u','kMicSi         = 3u')
    once('kTxmAdcMux2Cfg0, 0x0fu, 1u','kTxmAdcMux2Cfg0, 0x0fu, 5u')
    once('0x3025u, 0x3fu, 0x10u','0x3025u, 0x3fu, 0x22u')
    once('0x3410u, 0x0fu, 3u','0x3410u, 0x0fu, 5u')
    text=text[:text.index('// Default stock capture gain')]+'''// .117 ADC1 Volume. Use unity digital gain in the decimator.
constexpr uint8_t kMicAdcVol = 12u;
constexpr uint8_t kMicDecVol = 0u;

'''+text[text.index('constexpr uint32_t swrDevId1'):]
    text=text.replace(' // +14 dB digital gain','')
    text=text[:text.index('bool powerOnWcd9395()')]+('#include "HesMicPower.inc"\n'+
         text[text.index('bool bringUpWcd9395Codec()'):].replace('cdcField(','applyField('))
    once('    if (!powerOnWcd9395()) return -1;', '    if (route.saved || !powerOnWcd9395()) return -1;')
    once('    regUpd(gMic.va, kTxmMclkCtl,','    if(!rememberPath())return -2;\n    regUpd(gMic.va, kTxmMclkCtl,')
    once('    if (!running) {','''    if(!rememberDecimator())return -3;
    if (!running) {''')
    once('            if (fn == 0u || fn == 1u) {','''            if (fn!=0 && fn!=1)return -3;
            if (!remember(gMic.lpi,off,0x1bffu))return -3;
            {''')
    once('| kPull[i] | (1u << 2) |','| kPull[i] | (1u << 2) | (1u << 6) |')
    once('        regWr(gMic.swr, kSwrFrameCtrl0, kMicFrameCtrl);','''        route.ownMaster=true;
        regWr(gMic.swr, kSwrFrameCtrl0, kMicFrameCtrl);''')
    once('    if (chipId0 < 0 || chipId1 < 0) return -5;','''    if (chipId0 < 0 || chipId1 < 0 || (chipId0==255 && chipId1==255))return -5;
    if((regRd(gMic.swr,swrDpPortCtrl(kMicMasterPort,0))|
        regRd(gMic.swr,swrDpPortCtrl(kMicMasterPort,1)))&0xff000000u)return -5;
    route.allowWrites=true;''')
    once('    if (!swrProgramBank(gMic.curBank ^ 1u) || !swrBankSwitch()) {',
         '    route.ports=true;\n    if (!swrProgramBank(gMic.curBank ^ 1u) || !swrBankSwitch()) {')
    once('    if (hasAdpt) regWr(gMic.txm, kTxmTx2AdptCtl, 0u);','''    if(hasAdpt) {
        if(!remember(gMic.txm,kTxmTx2AdptCtl,~0u))return -2;
        regWr(gMic.txm,kTxmTx2AdptCtl,0);
    }''')
    i=text.index('    (void)applyField(0x3405u')
    text=text[:i]+'''    // Keep PGA_MUTE set until both graphs and DMA reads are live.
    if(!applyField(0x3405u,0xffu,0u))return -3;
'''+text[text.index('    gMic.decStarted = true;',i):]
    once('    iceland_power_log("hes-mic: TX DEC2 live','    iceland_power_log("hes-mic: TX DEC2 configured')
    return text+'\n#include "HesMicStop.inc"\n'

def service():
    src=(root/'sheng/package/ShengAudioService.cpp').read_text()
    def replace(a,b):
        nonlocal src
        assert src.count(a)==1,a
        src=src.replace(a,b)
    replace('#include "ShengAudioClient.h"','#include "ShengAudioClient.h"\n#include "HesMicService.h"\n#include "HesDpaService.h"')
    replace('    ShengAudioClient client = {};','''    ShengAudioClient client = {};
    HesInputEndpoint input;
    HesDpaEndpoint display;
    bool inputOnly=false,displayOnly=false;''')
    replace('        owner = task;', '''        inputOnly=type==HesMicClientType;
        displayOnly=type==HesDpaClientType;
        if((inputOnly || displayOnly) && !hesInputHost(task))return false;
        owner = task;''')
    replace('        native_audio_service[1] =','''        if(inputOnly && !input.open())return false;
        if(displayOnly && !display.open())return false;
        native_audio_service[1] =''')
    replace('    IOReturn clientClose() override {','''    void free() override {
        display.release();
        input.release();
        IOUserClient::free();
    }
    IOReturn clientClose() override {
        if(inputOnly)input.close();
        if(displayOnly)display.close();''')
    replace('        IOBufferMemoryDescriptor *m = sheng_audio_memory(type);','''        if(inputOnly)return hesInputHost(owner)?input.map(type,options,memory):kIOReturnNotPrivileged;
        if(displayOnly)return hesInputHost(owner)?display.map(type,options,memory):kIOReturnNotPrivileged;
        if(type==ShengAudioMemoryInput)return kIOReturnNotPrivileged;
        IOBufferMemoryDescriptor *m = sheng_audio_memory(type);''')
    replace('        if (!args || !audio) return kIOReturnBadArgument;','''        if (!args || !audio) return kIOReturnBadArgument;
        if(inputOnly || displayOnly) {
            if(!hesInputHost(owner))return kIOReturnNotPrivileged;
            if(args->scalarInputCount || args->structureInputSize || args->scalarOutputCount ||
               args->structureOutputSize || args->structureInputDescriptor || args->structureOutputDescriptor)
                return kIOReturnBadArgument;
            return displayOnly?display.request(selector):input.request(selector);
        }
        if(selector==ShengAudioStartInput || selector==ShengAudioStopInput)return kIOReturnNotPrivileged;''')
    replace('OSDefineMetaClassAndStructors(ShengAudio, IOService)', '''OSDefineMetaClassAndStructors(ShengAudio, IOService)
#include <IOKit/IOMessage.h>
static ShengAudio *dpaProvider;
extern "C" void hes_dpa_notify(void){
    if(auto *s=__atomic_load_n(&dpaProvider,__ATOMIC_ACQUIRE))
        s->messageClients(kIOMessageServicePropertyChange);
}''')
    replace('    native_audio_service[0] = 1;', '''    // The built-in provider stays attached until shutdown.
    __atomic_store_n(&dpaProvider,audio,__ATOMIC_RELEASE);
    native_audio_service[0] = 1;
    hes_dpa_notify();''')
    return src
