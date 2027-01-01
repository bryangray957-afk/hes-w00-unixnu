// Guest-only controller. All hardware operations and trial expiry belong to
// the serialized display driver, including when this process has quit.
#import <AppKit/AppKit.h>
#import <IOKit/IOKitLib.h>
#import "HesRefresh.h"

static const unsigned choices[]={0,HES_REFRESH_RATES};
static uint64_t readStatus(void){
    io_service_t s=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("HesBacklight"));
    if(!s)return 0;
    id val=CFBridgingRelease(IORegistryEntryCreateCFProperty(s,CFSTR(HES_REFRESH_STATUS),NULL,0));
    IOObjectRelease(s);
    return [val isKindOfClass:NSNumber.class]?[val unsignedLongLongValue]:0;
}
static BOOL sendSelection(BOOL keep,unsigned value){
    io_service_t s=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("HesBacklight"));
    if(!s)return NO;
    CFStringRef key=keep?CFSTR(HES_REFRESH_KEEP):CFSTR(HES_REFRESH_SET);
    kern_return_t rc=IORegistryEntrySetCFProperty(s,key,(__bridge CFNumberRef)@(value));
    IOObjectRelease(s);
    return rc==KERN_SUCCESS;
}
static NSString *modeTitle(unsigned hz){
    return hz?[NSString stringWithFormat:@"%u Hz",hz]:@"自动";
}
static NSString *explanation(uint64_t s){
    switch(hes_rate_state(s)){
    case HesRateReady:return hes_rate_mode(s)?@"亮屏时固定刷新率。唤醒后恢复所选档位。":@"静置约 1.5 秒降至 60 Hz，操作时恢复启动高档。";
    case HesRatePending:return @"正在等待面板确认，请稍候。";
    case HesRateTrial:return [NSString stringWithFormat:@"请在 %u 秒内确认画面正常，否则将恢复上一设置。",hes_rate_seconds(s)];
    case HesRateReverted:return @"未保留上次更改，已退回上一设置。";
    case HesRateRestoring:return @"正在恢复上一档，等待面板回报。";
    case HesRateDark:return @"熄屏期间暂停调整。";
    case HesRateUnconfirmed:return @"尚未确认面板时序，驱动将自动重试。";
    default:return @"尚未取得内屏控制权，请稍后再试。";
    }
}
@interface HESRefreshPanel : NSObject<NSApplicationDelegate>
@end
@implementation HESRefreshPanel {
    NSWindow *window;
    NSTextField *reading,*detail,*hint;
    NSPopUpButton *menu;
    NSButton *apply,*keep;
    NSTimer *timer;
    uint64_t shown;
    double holdUntil;
    BOOL edited;
}
- (NSTextField *)label:(NSString *)text y:(CGFloat)y size:(CGFloat)size {
    NSTextField *v=[NSTextField labelWithString:text];
    v.font=[NSFont systemFontOfSize:size weight:size>=20?NSFontWeightSemibold:NSFontWeightRegular];
    v.frame=NSMakeRect(24,y,416,size+12);
    [window.contentView addSubview:v];
    return v;
}
- (void)applicationDidFinishLaunching:(NSNotification *)note {
    window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,464,248)
          styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable
          backing:NSBackingStoreBuffered defer:NO];
    window.title=@"内屏刷新率";window.releasedWhenClosed=NO;
    reading=[self label:@"正在读取面板…" y:191 size:24];
    detail=[self label:@"" y:157 size:14];
    menu=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(20,105,204,36) pullsDown:NO];
    for(unsigned i=0;i<sizeof(choices)/sizeof(*choices);++i){
        [menu addItemWithTitle:modeTitle(choices[i])];menu.lastItem.tag=choices[i];
    }
    menu.controlSize=NSControlSizeLarge;menu.target=self;menu.action=@selector(changed:);
    [menu setAccessibilityLabel:@"刷新率档位"];
    [window.contentView addSubview:menu];
    apply=[NSButton buttonWithTitle:@"应用" target:self action:@selector(apply:)];
    keep=[NSButton buttonWithTitle:@"保留此档" target:self action:@selector(keep:)];
    apply.frame=NSMakeRect(230,104,86,38);keep.frame=NSMakeRect(318,104,125,38);
    for(NSButton *button in @[apply,keep]){
        button.controlSize=NSControlSizeLarge;[window.contentView addSubview:button];
    }
    hint=[self label:@"185 和 240 Hz 先试用 12 秒，未确认会自动退回。" y:61 size:13];
    hint.textColor=NSColor.secondaryLabelColor;
    [self label:@"设置仅对本次开机有效。面板刷新率与应用帧率可能不同。" y:26 size:13].textColor=NSColor.secondaryLabelColor;
    [self refresh:nil];[window center];[window makeKeyAndOrderFront:nil];[NSApp activate];
    timer=[NSTimer scheduledTimerWithTimeInterval:0.5 target:self selector:@selector(refresh:) userInfo:nil repeats:YES];
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app{return YES;}
- (void)applicationWillTerminate:(NSNotification *)note{[timer invalidate];}
- (void)changed:(id)sender{edited=YES;}
- (void)sent:(BOOL)ok {
    holdUntil=NSProcessInfo.processInfo.systemUptime+(ok?1.1:2.0);
    detail.stringValue=ok?@"已提交，正在核对面板回报。":@"请求未受理，请检查内屏状态。";
    if(ok)edited=NO;
    keep.enabled=NO;
}
- (void)apply:(id)sender{
    NSInteger value=menu.selectedTag;
    [self sent:hes_valid_selection(value) && sendSelection(NO,(unsigned)value)];
}
- (void)keep:(id)sender{
    [self sent:hes_rate_state(shown)==HesRateTrial && sendSelection(YES,hes_rate_ticket(shown))];
}
- (void)refresh:(id)sender{
    shown=readStatus();
    const unsigned actual=hes_rate_actual(shown),state=hes_rate_state(shown);
    reading.stringValue=actual?[NSString stringWithFormat:@"内屏 %u Hz　·　%@",actual,modeTitle(hes_rate_mode(shown))]:@"内屏刷新率待确认";
    menu.enabled=apply.enabled=state!=HesRateOff && state!=HesRateDark;
    if(NSProcessInfo.processInfo.systemUptime<holdUntil)return;
    if(!edited)[menu selectItemWithTag:hes_rate_mode(shown)];
    keep.enabled=state==HesRateTrial;
    detail.stringValue=explanation(shown);
}
@end

int main(int argc,const char **argv){
    @autoreleasepool {
        if(argc==2 && !strcmp(argv[1],"--self-test")){
            for(unsigned i=0;i<sizeof(choices)/sizeof(*choices);++i)
                if(!hes_valid_selection(choices[i]) || !modeTitle(choices[i]).length)return 1;
            return ![explanation(((uint64_t)HesRateTrial<<16)|(12u<<24)) containsString:@"12"];
        }
        NSApplication *app=NSApplication.sharedApplication;
        __attribute__((objc_precise_lifetime)) HESRefreshPanel *delegate=[HESRefreshPanel new];
        app.delegate=delegate;[app setActivationPolicy:NSApplicationActivationPolicyRegular];[app run];
    }
    return 0;
}
