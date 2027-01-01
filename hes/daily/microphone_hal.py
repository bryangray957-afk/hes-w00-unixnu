"""Build a separate input HAL with Sheng's AudioServerPlugIn objects.

The deployed M6 output HAL stays intact. There is no background agent.
The only consumer is the macOS CoreAudio driver service.
"""
import hashlib,json,os,plistlib,re,subprocess
from pathlib import Path
here=Path(__file__).resolve().parent
root=here.parents[1]
shared=root/'sheng/hal'
identifier='org.unixnu.hes.microphone'
factory='1B4BB6DE-B42B-4376-85DE-C7FB5D388629'
prefix=Path('Library/Audio/Plug-Ins/HAL/HesMicrophone.driver')
exe=Path('Contents/MacOS/HesMicrophone')

def source():
    src=(shared/'ShengAudioPlugIn.c').read_text()
    def part(a,b):
        i=src.index(a)
        return src[i:src.index(b,i+len(a))]
    s=src[:src.index('enum {kPlugIn =')]+'''enum { kPlugIn=kAudioObjectPlugInObject,kDevice=2,kInStream=4,kInVolume=6 };
#define kDeviceUID "HES.W00.WCD939x.AMIC1"
#define kModelUID "HES.W00.WCD939x"
static const Float64 kRate=SHENG_AUDIO_RATE;
'''
    s+=part('static AudioStreamBasicDescription format(', 'static UInt32 periodFrames(')
    s+='#include "HesMicHal.inc"\n'
    s+=part('static HRESULT QueryInterface(', '#include <mach-o/dyld.h>')
    s+=part('static OSStatus CreateDevice(', 'static void trace(')
    s+='''static OSStatus IsPropertySettable(AudioServerPlugInDriverRef d,AudioObjectID o,pid_t pid,
                              const AudioObjectPropertyAddress *a,Boolean *out) {
    if(!a || !out)return kAudioHardwareIllegalOperationError;
    AudioObjectPropertySelector id=a->mSelector;
    *out=(o==kInVolume && (id==kAudioLevelControlPropertyScalarValue || id==kAudioLevelControlPropertyDecibelValue)) ||
         (o==kInStream && (id==kAudioStreamPropertyIsActive || id==kAudioStreamPropertyVirtualFormat ||
                           id==kAudioStreamPropertyPhysicalFormat)) ||
         (o==kDevice && id==kAudioDevicePropertyNominalSampleRate);
    return HasProperty(d,o,pid,a)?0:kAudioHardwareUnknownPropertyError;
}
static OSStatus SetPropertyData(AudioServerPlugInDriverRef d,AudioObjectID o,pid_t pid,
             const AudioObjectPropertyAddress *a,UInt32 qs,const void *q,UInt32 size,const void *data) {
    (void)d;(void)pid;(void)qs;(void)q;
    if(!a || !data)return kAudioHardwareIllegalOperationError;
    if(o==kInStream && a->mSelector==kAudioStreamPropertyIsActive){
        if(size!=sizeof(UInt32))return kAudioHardwareBadPropertySizeError;
        UInt32 enable=!!*(const UInt32 *)data;
        pthread_mutex_lock(&gLock);
        int err=0;
        if(atomic_exchange(&gActive,enable)!=enable && !enable)err=disarm();
        pthread_mutex_unlock(&gLock);
        return err?kAudioHardwareNotRunningError:0;
    }
    if(o==kInStream && (a->mSelector==kAudioStreamPropertyVirtualFormat ||
                         a->mSelector==kAudioStreamPropertyPhysicalFormat)){
        const AudioStreamBasicDescription *f=data;
        AudioStreamBasicDescription want=format(1);
        return size==sizeof(*f) && f->mSampleRate==want.mSampleRate && f->mFormatID==want.mFormatID &&
            f->mFormatFlags==want.mFormatFlags && f->mChannelsPerFrame==1 && f->mFramesPerPacket==1 &&
            f->mBytesPerFrame==4 && f->mBytesPerPacket==4 && f->mBitsPerChannel==32?
            0:kAudioDeviceUnsupportedFormatError;
    }
    if(o==kDevice && a->mSelector==kAudioDevicePropertyNominalSampleRate)
        return size==sizeof(Float64) && *(const Float64 *)data==kRate?0:kAudioDeviceUnsupportedFormatError;
'''
    s+=part('    if (o == kInVolume && size >= sizeof(Float32)) {','    if ((o == kOutStream || o == kInStream) && (a->mSelector == kAudioStreamPropertyVirtualFormat').replace(
        '        Float32 v = *(const Float32 *)data;', '        Float32 v = *(const Float32 *)data;\n        if(!isfinite(v))return kAudioHardwareIllegalOperationError;').replace(
        '        gHost->PropertiesChanged','        if(gHost)gHost->PropertiesChanged')
    s+='''    return kAudioHardwareUnknownPropertyError;
}
static Boolean HasProperty(AudioServerPlugInDriverRef d,AudioObjectID o,pid_t pid,const AudioObjectPropertyAddress *a){
    UInt32 size=0;
    return GetPropertyDataSize(d,o,pid,a,0,NULL,&size)==0;
}
static OSStatus GetPropertyDataSize(AudioServerPlugInDriverRef d,AudioObjectID o,pid_t pid,
            const AudioObjectPropertyAddress *a,UInt32 qs,const void *q,UInt32 *size) {
    if(!a || !size)return kAudioHardwareIllegalOperationError;
    uint64_t scratch[128]={0};
    return GetPropertyData(d,o,pid,a,qs,q,sizeof scratch,size,scratch);
}
static UInt32 objects(AudioObjectID o,AudioObjectPropertyScope scope,AudioObjectID *list){
    if(o!=kDevice || scope==kAudioObjectPropertyScopeOutput)return 0;
    list[0]=kInStream;
    list[1]=kInVolume;
    return 2;
}
static OSStatus GetPropertyData(AudioServerPlugInDriverRef d,AudioObjectID o,pid_t pid,
             const AudioObjectPropertyAddress *a,UInt32 qs,const void *q,UInt32 inDataSize,UInt32 *outDataSize,void *outData) {
    (void)d;(void)pid;
    if(!a || !outDataSize || (inDataSize && !outData))return kAudioHardwareIllegalOperationError;
    const AudioObjectPropertySelector s=a->mSelector;
    if(o!=kPlugIn && o!=kDevice && o!=kInStream && o!=kInVolume)return kAudioHardwareBadObjectError;
'''
    props=part('    if (o <= kMute && (s == kAudioObjectPropertyCustomPropertyInfoList','    case kVolume:')
    props+=part('    case kInVolume: {','// Every property the audio server asks for')
    def replace(a,b,n=1):
        nonlocal props
        assert props.count(a)==n,(a,props.count(a))
        props=props.replace(a,b)
    replace('o <= kMute && ','')
    replace('(o == kOutStream || o == kInStream)','o == kInStream')
    replace('qs >= sizeof(CFStringRef) ?', 'q && qs >= sizeof(CFStringRef) ?')
    replace('kAudioDevicePropertyDeviceCanBeDefaultDevice: REPLY(UInt32, 1);',
            'kAudioDevicePropertyDeviceCanBeDefaultDevice: REPLY(UInt32, a->mScope!=kAudioObjectPropertyScopeOutput);')
    replace('kAudioDevicePropertyDeviceCanBeDefaultSystemDevice: REPLY(UInt32, 1);',
            'kAudioDevicePropertyDeviceCanBeDefaultSystemDevice: REPLY(UInt32, 0);')
    replace('a->mScope == kAudioObjectPropertyScopeInput ? inputLatencyFrames() : outputLatencyFrames()', 'HesMicPeriod')
    replace('a->mScope == kAudioObjectPropertyScopeInput ? inputSafetyOffsetFrames() : outputSafetyOffsetFrames()', 'HesMicPeriod+960')
    replace('a->mScope == kAudioObjectPropertyScopeInput ? 1 : 2','1',2)
    replace('list[i] == kVolume || list[i] == kMute || ','')
    replace('    case kOutStream:\n','')
    replace('o == kOutStream ? 2 : 1','1')
    replace('if (o == kOutStream) REPLY_STR("Speaker"); ','')
    replace('o == kOutStream ? kAudioStreamTerminalTypeSpeaker : ','')
    replace('kAudioStreamPropertyIsActive: REPLY(UInt32, 1);','kAudioStreamPropertyIsActive: REPLY(UInt32, atomic_load(&gActive));')
    props=props.replace('"Speaker"','"内建麦克风"').replace('"Microphone"','"内建麦克风"')
    # This is the onboard codec. Keep its display name and transport unambiguous.
    props=props[:props.index('        // Thunderbolt:')]+props[props.index('        case kAudioDevicePropertyTransportType:'):]
    props=props.replace('kAudioDeviceTransportTypeThunderbolt','kAudioDeviceTransportTypeBuiltIn')
    s+=props
    s+=src[src.index('static OSStatus EndIOOperation('):].replace('ShengAudio_Create','HesMicrophone_Create')
    assert not any(w in s for w in ('watchAudioServer','gControl','kOutStream','kMute','SetHostClock',
                                     'StartOutput','interpose','hookThrow','trace(','kVolume'))
    return s

def build(out,*,prefix=prefix,exe=exe,identifier=identifier,factory=factory,source=source):
    out=Path(out)
    bundle=out/prefix.name
    binary=bundle/exe
    binary.parent.mkdir(parents=True,exist_ok=True)
    c=out/(exe.name+'.c')
    c.write_text(source())
    target='arm64e-apple-macos27.0'
    sdk=subprocess.check_output(['xcrun','--sdk','macosx','--show-sdk-path'],text=True).strip()
    subprocess.run(['xcrun','clang','-target',target,'-isysroot',sdk,'-O2','-g0','-Wall','-Wextra','-Werror',
                    '-bundle','-fvisibility=hidden','-I',here,'-I',shared,'-I',root/'sheng/package',
                    '-framework','CoreFoundation','-framework','IOKit',c,'-o',binary],check=True)
    info=plistlib.loads((shared/'Info.plist').read_bytes())
    info.update(CFBundleExecutable=exe.name,CFBundleName=exe.name,
                CFBundleIdentifier=identifier,CFBundleSupportedPlatforms=['MacOSX'],LSMinimumSystemVersion='27.0',
                CFPlugInFactories={factory:exe.name+'_Create'},
                CFPlugInTypes={'443ABAB8-E7B3-491A-B985-BEB9187030DB':[factory]})
    info.pop('MinimumOSVersion')
    (bundle/'Contents/Info.plist').write_bytes(plistlib.dumps(info))
    subprocess.run(['codesign','--force','--sign','-','--pagesize','4096','--identifier',identifier,bundle],check=True)
    subprocess.run(['codesign','--verify','--strict',bundle],check=True)
    detail=subprocess.run(['codesign','-dvvvv',bundle],text=True,capture_output=True,check=True)
    h=re.search(r'^CDHash=([a-f0-9]{40})$',detail.stderr,re.M)[1]
    (out/'trust.json').write_text(json.dumps(dict(cdhash=h,sha256=hashlib.sha256(binary.read_bytes()).hexdigest()))+'\n')
    print('HES CoreAudio HAL',exe.name,h)

if __name__=='__main__':build(Path(os.environ['HES_DAILY_WORK'])/'mic')

def check_guest(mount):
    base=mount/'System/Library/Frameworks/CoreAudio.framework/Versions/A/XPCServices'
    # Sealed OS XPCs use Apple's system resource envelope. The host's
    # third-party bundle verifier rejects it as obsolete. Pin the complete
    # guest XPC tree including its code signature and resources instead.
    for suffix,sha in (('','bd205c2211fa45065f9d581101267b634957eed388e814e180817b4745aa0303'),
                       ('.helper','f484f506c1df90cd49039c21b73afb2aa9f42ac2023efcaf359975104a4dff5a')):
        name='com.apple.audio.Core-Audio-Driver-Service'+suffix
        p=base/(name+'.xpc')
        f=p/'Contents/MacOS'/name
        h=hashlib.sha256()
        for path in sorted(p.rglob('*')):
            if path.is_symlink():raise ValueError('Unexpected CoreAudio link')
            if path.is_dir():continue
            h.update((str(path.relative_to(p))+'\0').encode())
            h.update(hashlib.sha256(path.read_bytes()).digest())
        if f.resolve()!=f or h.hexdigest()!=sha:
            raise ValueError('Unexpected guest audio service')
        data=subprocess.run(['codesign','-d','--entitlements',':-',f],capture_output=True,check=True)
        if plistlib.loads(data.stdout).get('com.apple.private.audio.driver-host') is not True:
            raise ValueError('Guest CoreAudio host entitlement missing')
    print('Guest CoreAudio driver host and helper match pinned OS bytes and entitlements')

def verify_bundle(folder,original,hashes,expected,*,prefix=prefix,exe=exe,identifier=identifier,factory=factory):
    bundle=folder/prefix
    files={exe,Path('Contents/Info.plist'),Path('Contents/_CodeSignature/CodeResources')}
    assert set(p.relative_to(bundle) for p in bundle.rglob('*') if p.is_file())==files
    assert (bundle/exe).stat().st_mode&0o777==0o755
    assert all((bundle/p).read_bytes()==(original/p).read_bytes() for p in files)
    info=plistlib.loads((bundle/'Contents/Info.plist').read_bytes())
    assert info['CFBundleIdentifier']==identifier and info['CFPlugInFactories']=={factory:exe.name+'_Create'}
    assert info['CFBundleExecutable']==exe.name
    assert hashes.count(expected)==1
    subprocess.run(['codesign','--verify','--strict',bundle],check=True)
    print('HES',exe.name,'independent factory, identity and audio client checked')
