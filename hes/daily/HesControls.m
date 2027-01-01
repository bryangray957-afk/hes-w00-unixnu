// Guest-only, local controls. Read status through IOKit and adjust the
// selected HES speaker via Core Audio. No privileged helper or network probe.
#import <Cocoa/Cocoa.h>
#import <CoreAudio/CoreAudio.h>
#import "HesReadings.h"
static BOOL request(NSString *name,NSNumber *value){
    io_service_t s=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("HesBacklight"));
    if(!s)return NO;
    kern_return_t rc=IORegistryEntrySetCFProperty(s,(__bridge CFStringRef)name,(__bridge CFTypeRef)value);
    IOObjectRelease(s);
    return rc==KERN_SUCCESS;
}
static OSStatus getAudio(AudioObjectID dev,AudioObjectPropertySelector sel,
                         AudioObjectPropertyScope scope,void *out,UInt32 size){
    AudioObjectPropertyAddress a={sel,scope,kAudioObjectPropertyElementMain};
    return AudioObjectGetPropertyData(dev,&a,0,NULL,&size,out);
}
static AudioDeviceID speaker(void){
    AudioDeviceID dev=kAudioObjectUnknown;
    if(getAudio(kAudioObjectSystemObject,kAudioHardwarePropertyDefaultOutputDevice,
                kAudioObjectPropertyScopeGlobal,&dev,sizeof dev) || !dev)return 0;
    CFStringRef raw=NULL;
    if(getAudio(dev,kAudioDevicePropertyDeviceUID,kAudioObjectPropertyScopeGlobal,&raw,sizeof raw))return 0;
    NSString *uid=CFBridgingRelease(raw);
    return [uid isEqualToString:@"ShengAudioDevice"] ? dev : 0;
}
static BOOL setAudio(AudioObjectPropertySelector sel,const void *v,UInt32 size){
    AudioDeviceID dev=speaker();
    AudioObjectPropertyAddress a={sel,kAudioObjectPropertyScopeOutput,kAudioObjectPropertyElementMain};
    return dev && !AudioObjectSetPropertyData(dev,&a,0,NULL,size,v);
}
@interface HESControls : NSObject<NSApplicationDelegate>
@end
@implementation HESControls {
    NSWindow *window;
    NSSlider *level,*volume;
    NSSwitch *automatic,*mute;
    NSTextField *percent,*state,*ambient,*lvalue,*vvalue,*audio,*wifi,*bluetooth,*keys,*message;
    NSButton *blank;
    NSTimer *timer;
    double holdUntil;
}
- (NSTextField *)label:(NSString *)text x:(int)x top:(int)y w:(int)w size:(int)n {
    NSTextField *v=[NSTextField labelWithString:text];
    v.font=[NSFont systemFontOfSize:n weight:n>=18?NSFontWeightSemibold:NSFontWeightRegular];
    v.frame=NSMakeRect(x,590-y-26,w,26);
    v.lineBreakMode=NSLineBreakByTruncatingTail;
    [window.contentView addSubview:v];
    return v;
}
- (NSTextField *)info:(NSString *)title top:(int)y {
    [self label:title x:26 top:y w:140 size:15];
    NSTextField *f=[self label:@"" x:160 top:y w:286 size:15];
    f.alignment=NSTextAlignmentRight;
    f.textColor=NSColor.secondaryLabelColor;
    return f;
}
- (void)line:(int)y {
    NSBox *b=[[NSBox alloc]initWithFrame:NSMakeRect(24,590-y,424,1)];
    b.boxType=NSBoxSeparator;
    [window.contentView addSubview:b];
}
- (NSSlider *)slider:(int)y max:(int)m action:(SEL)sel {
    NSSlider *s=[NSSlider sliderWithValue:0 minValue:0 maxValue:m target:self action:sel];
    s.controlSize=NSControlSizeLarge;
    s.frame=NSMakeRect(23,590-y-34,426,34);
    s.continuous=YES;
    [window.contentView addSubview:s];
    return s;
}
- (NSSwitch *)toggle:(int)x top:(int)y action:(SEL)sel {
    NSSwitch *s=[[NSSwitch alloc]initWithFrame:NSMakeRect(x,590-y-25,48,25)];
    s.target=self;s.action=sel;
    [window.contentView addSubview:s];
    return s;
}
- (void)applicationDidFinishLaunching:(NSNotification *)n {
    window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,472,590)
              styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable
              backing:NSBackingStoreBuffered defer:NO];
    window.title=@"平板控制";
    window.releasedWhenClosed=NO;
    [self label:@"电池" x:26 top:20 w:102 size:19];
    percent=[self label:@"" x:118 top:20 w:328 size:19];percent.alignment=NSTextAlignmentRight;
    state=[self label:@"" x:26 top:55 w:420 size:14];state.textColor=NSColor.secondaryLabelColor;
    [self line:90];
    [self label:@"屏幕亮度" x:26 top:109 w:122 size:18];
    lvalue=[self label:@"" x:156 top:110 w:134 size:15];
    blank=[NSButton buttonWithTitle:@"熄屏" target:self action:@selector(blank:)];
    blank.frame=NSMakeRect(343,590-102-36,108,36);blank.controlSize=NSControlSizeLarge;
    [window.contentView addSubview:blank];
    level=[self slider:143 max:HesMaxLevel action:@selector(level:)];
    [level setAccessibilityLabel:@"屏幕亮度"];
    [self label:@"自动亮度" x:26 top:191 w:115 size:15];
    ambient=[self label:@"" x:143 top:191 w:243 size:14];
    ambient.textColor=NSColor.secondaryLabelColor;
    automatic=[self toggle:402 top:187 action:@selector(autoLight:)];
    [automatic setAccessibilityLabel:@"自动亮度"];
    [self line:230];
    [self label:@"扬声器" x:26 top:250 w:118 size:18];
    vvalue=[self label:@"" x:156 top:252 w:124 size:15];
    [self label:@"静音" x:352 top:252 w:44 size:15];
    mute=[self toggle:402 top:248 action:@selector(mute:)];
    [mute setAccessibilityLabel:@"扬声器静音"];
    volume=[self slider:285 max:100 action:@selector(volume:)];
    [volume setAccessibilityLabel:@"扬声器音量"];
    audio=[self label:@"" x:26 top:332 w:420 size:14];audio.textColor=NSColor.secondaryLabelColor;
    [self line:369];
    [self label:@"设备状态" x:26 top:389 w:170 size:18];
    wifi=[self info:@"Wi-Fi" top:428];
    bluetooth=[self info:@"蓝牙" top:463];
    keys=[self info:@"实体按键" top:498];
    message=[self label:@"" x:26 top:551 w:420 size:13];
    message.textColor=NSColor.secondaryLabelColor;
    [self update:nil];
    [window center];[window makeKeyAndOrderFront:nil];
    [NSApp activate];
    timer=[NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(update:) userInfo:nil repeats:YES];
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app {return YES;}
- (void)applicationWillTerminate:(NSNotification *)n {[timer invalidate];}
- (void)report:(BOOL)ok {
    holdUntil=NSProcessInfo.processInfo.systemUptime+(ok?1.3:3.0);
    message.stringValue=ok?@"":@"操作未生效，请检查设备状态。";
}
- (void)blank:(id)sender {[self report:request(@"HESBlank",@YES)];}
- (void)autoLight:(id)sender {[self report:request(@"HESAutomatic",@(automatic.state==NSControlStateValueOn))];}
- (void)level:(id)sender {
    int x=(int)lround(level.doubleValue);
    lvalue.stringValue=[NSString stringWithFormat:@"%d / %d",x+1,HesMaxLevel+1];
    [self report:request(@"brightness",@(x))];
}
- (void)volume:(id)sender {
    Float32 x=volume.floatValue/100;
    vvalue.stringValue=[NSString stringWithFormat:@"%.0f%%",volume.doubleValue];
    [self report:setAudio(kAudioDevicePropertyVolumeScalar,&x,sizeof x)];
}
- (void)mute:(id)sender {
    UInt32 x=mute.state==NSControlStateValueOn;
    [self report:setAudio(kAudioDevicePropertyMute,&x,sizeof x)];
}
- (void)update:(NSTimer *)unused {
    NSDictionary *d=properties("HesBacklight"),*b=properties("AppleSmartBattery");
    unsigned s=[d[@"HESDisplay"] unsignedIntValue];
    percent.stringValue=battery(b);
    NSMutableArray *parts=[NSMutableArray array];
    if(b[@"Voltage"])[parts addObject:[NSString stringWithFormat:@"%.2f V",[b[@"Voltage"] intValue]/1000.0]];
    if(b[@"Temperature"])[parts addObject:[NSString stringWithFormat:@"%.1f °C",[b[@"Temperature"] intValue]/100.0]];
    if(b[@"CycleCount"])[parts addObject:[NSString stringWithFormat:@"循环 %@ 次",b[@"CycleCount"]]];
    if(b[@"AppleRawMaxCapacity"])[parts addObject:[NSString stringWithFormat:@"%@ mAh",b[@"AppleRawMaxCapacity"]]];
    state.stringValue=parts.count?[parts componentsJoinedByString:@"    "]:@"尚无电池详情";
    ambient.stringValue=d[@"HESLux"]?[NSString stringWithFormat:@"%@ lx",d[@"HESLux"]]:@"等待环境光读数";
    int bt=[d[@"HESBluetooth"] intValue],sound=[d[@"HESAudio"] intValue];
    const unsigned flags=[d[@"HESWiFiSession"] unsignedIntValue];
    wifi.stringValue=wireless([d[@"HESWLAN"] intValue],flags,[d[@"HESAutoJoin"] unsignedIntValue],
                              (flags&4) && assigned());
    bluetooth.stringValue=bt<0?@"未能启动":bt==3?@"控制器已就绪":bt?@"正在启动":@"等待设备";
    keys.stringValue=(s&HesKeys)?@"已启用":@"未就绪";
    if(NSProcessInfo.processInfo.systemUptime<holdUntil)return;
    level.enabled=automatic.enabled=(s&HesDisplay) && !(s&HesDark);
    blank.enabled=level.enabled && !(s&(HesFailed|HesBusy)) && (s&HesKeys);
    level.integerValue=s&HesLevelMask;
    lvalue.stringValue=level.enabled?[NSString stringWithFormat:@"%u / %d",(s&HesLevelMask)+1,HesMaxLevel+1]:@"未就绪";
    automatic.state=(s&HesAutomatic)?NSControlStateValueOn:NSControlStateValueOff;
    AudioDeviceID dev=speaker();
    Float32 v=0;UInt32 m=0;
    volume.enabled=dev && sound>=20 && !getAudio(dev,kAudioDevicePropertyVolumeScalar,kAudioObjectPropertyScopeOutput,&v,sizeof v);
    mute.enabled=dev && sound>=20 && !getAudio(dev,kAudioDevicePropertyMute,kAudioObjectPropertyScopeOutput,&m,sizeof m);
    volume.doubleValue=v*100;
    mute.state=m?NSControlStateValueOn:NSControlStateValueOff;
    vvalue.stringValue=volume.enabled?[NSString stringWithFormat:@"%.0f%%",v*100.0]:@"—";
    audio.stringValue=sound<0?[NSString stringWithFormat:@"音频启动或播放异常（%d）",sound]:
        sound<20?@"等待音频设备":!dev?@"内建扬声器尚未成为默认输出":sound==22?@"正在传送音频":@"已选择内建扬声器";
    message.stringValue=(s&HesFailed)?@"屏幕未确认亮度调整，请稍后重试。":
        (s&HesKeys)?@"熄屏后，轻触屏幕或短按电源键唤醒。":@"按键未就绪时，熄屏按钮会停用。";
}
@end
int main(int argc,const char *argv[]){
    @autoreleasepool {
        if(argc==2 && !strcmp(argv[1],"--self-test")){
            struct sockaddr_in ip={.sin_family=AF_INET,.sin_addr.s_addr=htonl(0xa9fe0012)};
            if(usableAddress((struct sockaddr *)&ip))return 1;
            ip.sin_addr.s_addr=htonl(0xc0000201);
            return !(usableAddress((struct sockaddr *)&ip) && [battery(@{}) isEqual:@"等待读数"] &&
                [battery(@{@"CurrentCapacity":@0}) hasPrefix:@"0%"] &&
                [battery(@{@"CurrentCapacity":@45,@"IsCharging":@YES}) hasSuffix:@"充电中"] &&
                [battery(@{@"CurrentCapacity":@100,@"ExternalConnected":@YES,@"FullyCharged":@YES}) hasSuffix:@"已充满"] &&
                [battery(@{@"CurrentCapacity":@99,@"HESReadingStale":@YES}) hasSuffix:@"上次读数"] &&
                [wireless(20,3,0,NO) isEqual:@"已扫描，未连接"] &&
                [wireless(20,3,HesJoinAuth,NO) isEqual:@"正在自动连接"] &&
                [wireless(20,7,0,NO) isEqual:@"已关联，等待 IP"] &&
                [wireless(20,7,0,YES) isEqual:@"已连接，已获取 IP"]);
        }
        NSApplication *app=[NSApplication sharedApplication];
        __attribute__((objc_precise_lifetime)) HESControls *delegate=[HESControls new];
        app.delegate=delegate;
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        [app run];
        (void)delegate;
    }
    return 0;
}
