"""Use Sheng's CoreAudio HAL builder. Publish playback only, no mic IO."""
from pathlib import Path
import os,sys
os.environ['UNIXNU_PAGE_SIZE']='4096'
os.environ.pop('CCC_OVERRIDE_OPTIONS',None)
work=Path(os.environ['HES_DAILY_WORK']).resolve()
root=Path(__file__).resolve().parents[2]/'sheng'
src=(root/'hal/ShengAudioPlugIn.c').read_text()
def replace(before,after=''):
    global src
    assert src.count(before)==1,before
    src=src.replace(before,after)
replace('static int16_t *gOut, *gIn;', 'static int16_t *gOut;')
replace('gVolume = 1.0f;', 'gVolume = 0.38f;')
replace('void *control = NULL, *out = NULL, *in = NULL;', 'void *control = NULL, *out = NULL;')
replace(' || mapType(ShengAudioMemoryInput, &in)')
replace('gOut = out; gIn = in;', 'gOut = out;')
replace('        if (scope != kAudioObjectPropertyScopeOutput) list[n++] = kInStream;\n')
replace('        if (scope != kAudioObjectPropertyScopeOutput) list[n++] = kInVolume;\n')
replace('                call(ShengAudioStartInput);\n')
replace(' call(ShengAudioStopInput);')
replace(' || op == kAudioServerPlugInIOOperationReadInput;',';')
a=src.index('    } else if (op == kAudioServerPlugInIOOperationReadInput && stream == kInStream)')
b=src.index('    }\n    return 0;\n}',a)
src=src[:a]+src[b:]
src=src.replace('REPLY_STR("Speaker")','REPLY_STR("内建扬声器")')
assert 'ShengAudioStartInput' not in src and 'ShengAudioMemoryInput' not in src
# Leave the reference's disabled server tracing out of all HES builds,
# including the host simulation where the target does not use arm64e.
a=src.index('// ---- The audio server\'s view of the device')
src=src[:a]+src[src.index('// ---- IO ---',a):]
assert 'watchAudioServer' not in src
replace('case kAudioDevicePropertyDeviceCanBeDefaultDevice: REPLY(UInt32, 1);',
    'case kAudioDevicePropertyDeviceCanBeDefaultDevice: REPLY(UInt32, a->mScope != kAudioObjectPropertyScopeInput);')
replace('case kAudioDevicePropertyDeviceCanBeDefaultSystemDevice: REPLY(UInt32, 1);',
    'case kAudioDevicePropertyDeviceCanBeDefaultSystemDevice: REPLY(UInt32, a->mScope != kAudioObjectPropertyScopeInput);')
tmp=work/'HesAudioPlugIn.c'
tmp.write_text(src)
tool=root/'scripts/build-sheng-audio-hal.py'
s=tool.read_text().replace("str(ROOT / 'hal/ShengAudioPlugIn.c')","str(tmp_src)")
s=s.replace("'-I', str(PACKAGE)", "'-I', str(PACKAGE), '-I', str(ROOT / 'hal')")
sys.argv=[str(tool),str(work/'hal'),'arm64e-apple-macos27.0']
exec(compile(s,str(tool),'exec'),dict(__file__=str(tool),__name__='__main__',tmp_src=tmp))
