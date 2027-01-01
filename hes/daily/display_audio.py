"""HES .117 DPTX0. Share the tested CoreAudio property and bundle builder."""
from pathlib import Path
import runpy
from xml.etree import ElementTree as ET

here=Path(__file__).resolve().parent
root=here.parents[1]
hal=runpy.run_path(str(here/'microphone_hal.py'))
prefix=Path('Library/Audio/Plug-Ins/HAL/HesDisplayAudio.driver')
exe=Path('Contents/MacOS/HesDisplayAudio')
meta=dict(prefix=prefix,exe=exe,identifier='org.unixnu.hes.displayaudio',
          factory='CD0E38D0-15B0-4AE1-BC88-05099440B8B1')

def board():
    d=root/'private/hes-android/stock-117/tree/odm/etc/acdbdata/hes_fs19xx'
    cfg=ET.parse(d/'resourcemanager.xml')
    route,=[r for r in cfg.iter('out-device') if r.findtext('id')=='PAL_DEVICE_OUT_AUX_DIGITAL']
    for k,v in dict(back_end_name='DISPLAY_PORT-RX-0',channels='2',snd_device_name='display-port',
                    supported_bit_format='PAL_AUDIO_FMT_PCM_S24_3LE').items():
        assert route.findtext(k)==v,(k,v)
    paths=ET.parse(d/'mixer_paths.xml')
    path,=[p for p in paths.getroot().findall('path') if p.get('name')=='display-port']
    assert len(path)==0

def source():
    src=hal['source']()
    def replace(before,after,n=1):
        nonlocal src
        assert src.count(before)==n,(before,src.count(before))
        src=src.replace(before,after)
    src=src[src.index('#include'):]
    replace('#include "ShengAudioMic.h"','')
    replace('HesMicHal.inc','HesDpaHal.inc')
    replace('HES.W00.WCD939x.AMIC1','HES.W00.DisplayPort.SST0')
    replace('HES.W00.WCD939x','HES.W00.DisplayPort')
    replace('HesMicrophone_Create','HesDisplayAudio_Create')
    replace('内建麦克风','DisplayPort',3)
    replace('kAudioDeviceTransportTypeBuiltIn','kAudioDeviceTransportTypeDisplayPort')
    replace('kAudioStreamTerminalTypeMicrophone','kAudioStreamTerminalTypeDisplayPort')
    replace('kAudioStreamPropertyDirection: REPLY(UInt32, o == kInStream);',
            'kAudioStreamPropertyDirection: REPLY(UInt32, 0);')
    replace('kAudioControlPropertyScope: REPLY(AudioObjectPropertyScope, kAudioObjectPropertyScopeInput);',
            'kAudioControlPropertyScope: REPLY(AudioObjectPropertyScope, kAudioObjectPropertyScopeOutput);')
    replace('scope==kAudioObjectPropertyScopeOutput','scope==kAudioObjectPropertyScopeInput')
    replace('a->mScope!=kAudioObjectPropertyScopeOutput','a->mScope!=kAudioObjectPropertyScopeInput')
    replace('kAudioDevicePropertyDeviceIsAlive: REPLY(UInt32, 1);',
            'kAudioDevicePropertyDeviceIsAlive: REPLY(UInt32, atomic_load(&gPlug)!=0);')
    replace('if (inDataSize < sizeof(AudioObjectID))','if (!atomic_load(&gPlug) || inDataSize < sizeof(AudioObjectID))')
    replace('uid && CFStringCompare','atomic_load(&gPlug) && uid && CFStringCompare')
    replace('const UInt32 channels = 1;','const UInt32 channels = 2;',2)
    replace('((UInt32 *)outData)[1] = 1;', '((UInt32 *)outData)[1] = 2;')
    replace('want=format(1);','want=format(2);')
    replace('f->mChannelsPerFrame==1','f->mChannelsPerFrame==2')
    replace('f->mBytesPerFrame==4 && f->mBytesPerPacket==4','f->mBytesPerFrame==8 && f->mBytesPerPacket==8')
    replace('if(atomic_exchange(&gActive,enable)!=enable && !enable)err=disarm();',
            'if(atomic_exchange(&gActive,enable)!=enable)err=enable?(gIoUsers?arm():0):disarm();')
    replace('SHENG_AUDIO_MIC_MIN_DB, SHENG_AUDIO_MIC_MAX_DB','SHENG_VOLUME_MIN_DB, 0.f')
    replace('HesMicPeriod+960','HesDpaPeriod*2')
    replace('HesMicPeriod','HesDpaPeriod*4')
    for a,b in (('kInStream','kOutStream'),('kInVolume','kOutVolume'),('gInVolume','gOutVolume'),
                ('sheng_mic_volume_to_db','sheng_volume_to_db'),('sheng_mic_db_to_scalar','sheng_volume_to_scalar')):
        assert a in src
        src=src.replace(a,b)
    assert not any(v in src for v in ('HesMic','kInStream','kInVolume','StartInput','WCD939','Microphone','ReadInput'))
    return '// SPDX-License-Identifier: BSD-2-Clause-Patent\n'+src

def build(out):
    board()
    hal['build'](out,**meta,source=source)

def verify_bundle(folder,original,hashes,expected):
    hal['verify_bundle'](folder,original,hashes,expected,**meta)
