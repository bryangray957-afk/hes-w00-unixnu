// SPDX-License-Identifier: BSD-2-Clause-Patent
// This panel is launched by the desktop user. Opening it never lights a zone.
#import <AppKit/AppKit.h>
#include <fcntl.h>
#include <math.h>
#include <sys/stat.h>
#include <unistd.h>
#include "HesRgbMessages.h"
#include "HesFeedback.h"

// The shared color panel also exposes wide-gamut and extended-range
// colors. Convert to sRGB and saturate before assembling the 24-bit value.
static unsigned channel(CGFloat component){
    return (unsigned)lround(fmin(1.,fmax(0.,component))*255.);
}
static int device(void){
    int fd=open("/dev/hesrgb",O_RDWR|O_CLOEXEC|O_NOFOLLOW);
    struct stat st;
    if(fd<0)return -1;
    if(fstat(fd,&st) || !S_ISCHR(st.st_mode) || st.st_uid!=getuid() || (st.st_mode&0777)!=0600){
        close(fd);return -1;
    }
    return fd;
}
static BOOL readState(HesRgbInfo *s){
    int fd=device();
    if(fd<0)return NO;
    BOOL ok=read(fd,s,sizeof *s)==(ssize_t)sizeof *s;
    close(fd);
    return ok;
}
static NSTextField *caption(NSView *v,NSString *text,CGFloat x,CGFloat y,CGFloat width,CGFloat size){
    NSTextField *field=[NSTextField labelWithString:text];
    field.font=[NSFont systemFontOfSize:size];
    field.lineBreakMode=NSLineBreakByTruncatingTail;
    field.frame=NSMakeRect(x,y,width,size+9);
    [v addSubview:field];
    return field;
}
static NSButton *button(NSView *v,NSString *title,id owner,SEL target,CGFloat x,CGFloat y,CGFloat width){
    NSButton *b=[NSButton buttonWithTitle:title target:owner action:target];
    b.bezelStyle=NSBezelStylePush;
    b.frame=NSMakeRect(x,y,width,34);
    [v addSubview:b];
    return b;
}
@interface HesLighting : NSObject <NSApplicationDelegate>{
    NSWindow *window;
    NSSegmentedControl *modes,*zones;
    NSColorWell *color;
    NSTextField *status,*cycleCount,*hint,*source,*detail;
    NSSlider *cycles;
    NSButton *apply,*off,*left,*right;
    NSTextField *feedback,*fanValue,*fanHistory,*fanPctLabel;
    NSSegmentedControl *fanMode;
    NSSlider *fanSlider;
    BOOL fanSynced;
    NSTimeInterval lastFanSend;
    unsigned fanSample;
    NSTimeInterval fanUpdated;
    unsigned ack,errors,serviceStart;
    BOOL pending,stopping,canApply,wasReady,previousDark;
    unsigned lastAvailable;
    CFAbsoluteTime deadline;
}
@end
@implementation HesLighting
- (void)applicationDidFinishLaunching:(NSNotification *)n {
    window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,490,625)
        styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable
        backing:NSBackingStoreBuffered defer:NO];
    window.title=@"灯效、风扇与振动";
    window.releasedWhenClosed=NO;
    NSView *root=window.contentView;
    NSView *v=[[NSView alloc] initWithFrame:NSMakeRect(0,225,490,400)];
    [root addSubview:v];
    NSBox *line=[[NSBox alloc] initWithFrame:NSMakeRect(26,92,438,1)];
    line.boxType=NSBoxSeparator;
    [root addSubview:line];
    NSBox *fanLine=[[NSBox alloc] initWithFrame:NSMakeRect(26,227,438,1)];
    fanLine.boxType=NSBoxSeparator;
    [root addSubview:fanLine];
    caption(root,@"风扇",27,194,75,15);
    fanValue=caption(root,@"等待风扇读数",105,194,360,13);
    fanValue.alignment=NSTextAlignmentRight;
    fanMode=[NSSegmentedControl segmentedControlWithLabels:@[@"自动温控",@"手动调速"]
        trackingMode:NSSegmentSwitchTrackingSelectOne target:self action:@selector(fanModeChanged:)];
    fanMode.frame=NSMakeRect(27,152,168,28);
    fanMode.selectedSegment=0;
    [root addSubview:fanMode];
    fanSlider=[NSSlider sliderWithValue:50 minValue:0 maxValue:100 target:self action:@selector(fanSliderChanged:)];
    fanSlider.frame=NSMakeRect(204,154,198,25);
    fanSlider.continuous=YES;
    [root addSubview:fanSlider];
    fanPctLabel=caption(root,@"自动",408,154,62,13);
    fanPctLabel.alignment=NSTextAlignmentRight;
    fanHistory=caption(root,@"",27,122,438,12);
    fanHistory.textColor=NSColor.secondaryLabelColor;
    NSTextField *fanHint=caption(root,@"手动滑块：0% 停止，20%–100% 调速；芯片 ≥74.5 °C 自动接管散热。",27,100,438,11);
    fanHint.textColor=NSColor.secondaryLabelColor;
    caption(root,@"振动",27,50,207,15);
    feedback=caption(root,@"点击一次，短振 15 毫秒。",27,24,221,12);
    feedback.textColor=NSColor.secondaryLabelColor;
    left=button(root,@"试振左侧",self,@selector(pulse:),248,30,108);
    right=button(root,@"试振右侧",self,@selector(pulse:),360,30,108);
    NSTextField *head=caption(v,@"机身灯效",26,339,240,23);
    head.font=[NSFont boldSystemFontOfSize:23];
    source=caption(v,@"",260,345,198,12);
    source.alignment=NSTextAlignmentRight;
    source.textColor=NSColor.secondaryLabelColor;
    status=caption(v,@"正在查找灯光控制器…",27,316,438,13);
    detail=caption(v,@"",27,295,438,11);
    detail.textColor=NSColor.secondaryLabelColor;
    status.textColor=NSColor.secondaryLabelColor;
    caption(v,@"效果",27,249,62,14);
    modes=[NSSegmentedControl segmentedControlWithLabels:@[@"常亮",@"呼吸",@"流光",@"彩虹"]
        trackingMode:NSSegmentSwitchTrackingSelectOne target:self action:@selector(change:)];
    modes.frame=NSMakeRect(100,245,365,33);
    modes.selectedSegment=1;
    [v addSubview:modes];
    caption(v,@"区域",27,194,62,14);
    zones=[NSSegmentedControl segmentedControlWithLabels:@[@"1",@"2",@"3",@"4",@"5",@"6"]
        trackingMode:NSSegmentSwitchTrackingSelectAny target:self action:@selector(change:)];
    zones.frame=NSMakeRect(100,190,365,33);
    for(NSInteger i=0;i<HesRgbZones;i++)[zones setSelected:YES forSegment:i];
    [v addSubview:zones];
    caption(v,@"颜色",27,139,62,14);
    color=[[NSColorWell alloc] initWithFrame:NSMakeRect(102,135,80,33)];
    color.color=[NSColor colorWithSRGBRed:.12 green:.53 blue:1 alpha:1];
    [v addSubview:color];
    cycles=[NSSlider sliderWithValue:10 minValue:1 maxValue:120 target:self action:@selector(change:)];
    cycles.frame=NSMakeRect(198,139,152,25);
    [v addSubview:cycles];
    cycleCount=caption(v,@"",358,138,109,13);
    hint=caption(v,@"",27,92,435,12);
    hint.textColor=NSColor.secondaryLabelColor;
    off=button(v,@"全部关闭",self,@selector(apply:),22,29,120);
    apply=button(v,@"应用灯效",self,@selector(apply:),346,29,122);
    apply.keyEquivalent=@"\r";
    [self change:nil];
    [self refresh:nil];
    [NSTimer scheduledTimerWithTimeInterval:0.4 target:self selector:@selector(refresh:) userInfo:nil repeats:YES];
    [window center];
    [window makeKeyAndOrderFront:nil];
    [NSApp activate];
}
- (void)pulse:(NSButton *)sender {
    if((sender!=left && sender!=right) || !sender.enabled)return;
    const BOOL isLeft=sender==left;
    left.enabled=right.enabled=NO;
    feedback.stringValue=@"正在连接振动器…";
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        @autoreleasepool {
            const IOReturn result=hesClickOnce(isLeft?1:0);
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW,250*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
                NSString *text=@"振动器暂不可用，请稍后重试。";
                if(result==kIOReturnSuccess)text=isLeft?@"已发送左侧短振请求。":@"已发送右侧短振请求。";
                else if(result==kIOReturnNotPermitted || result==kIOReturnNotPrivileged)
                    text=@"系统未允许发送振动请求。";
                else if(result==kIOReturnNotFound)text=isLeft?@"尚未识别左侧振动器。":@"尚未识别右侧振动器。";
                else if(result==kIOReturnBusy)text=@"振动器忙或处于熄屏状态。";
                self->feedback.stringValue=text;
                self->left.enabled=self->right.enabled=YES;
            });
        }
    });
}
- (unsigned)mask {
    unsigned mask=0;
    for(NSInteger i=0;i<HesRgbZones;i++)
        if([zones isSelectedForSegment:i] && [zones isEnabledForSegment:i])mask|=1u<<i;
    return mask;
}
- (void)change:(id)sender {
    NSInteger mode=modes.selectedSegment;
    cycles.enabled=mode>0;
    color.enabled=mode!=3;
    cycleCount.stringValue=mode?[NSString stringWithFormat:@"循环 %ld 次",(long)cycles.integerValue]:@"";
    hint.stringValue=mode?@"每轮约 2 秒，播放结束或熄屏时关闭。可多选区域。":@"常亮持续到手动关闭或熄屏。可多选区域。";
    apply.enabled=[self mask] && !pending && canApply;
}
- (BOOL)sendFanControl:(unsigned)mode pct:(unsigned)pct {
    HesFanControl fc={mode,pct};
    if(!hes_fan_control_valid(&fc))return NO;
    int fd=device();
    BOOL ok=fd>=0 && write(fd,&fc,sizeof fc)==(ssize_t)sizeof fc;
    if(fd>=0)close(fd);
    return ok;
}
- (void)fanModeChanged:(id)sender {
    if(fanMode.selectedSegment==0){
        if([self sendFanControl:0 pct:0]){
            fanPctLabel.stringValue=@"自动";
        }
    }else{
        unsigned pct=(unsigned)lround(fanSlider.doubleValue);
        if(pct<20){pct=50;fanSlider.doubleValue=50;}
        if([self sendFanControl:1 pct:pct]){
            fanPctLabel.stringValue=[NSString stringWithFormat:@"%u%%",pct];
        }
    }
    lastFanSend=NSProcessInfo.processInfo.systemUptime;
}
- (void)fanSliderChanged:(id)sender {
    double raw=fanSlider.doubleValue;
    unsigned pct=raw<=0.5?0u:(raw<20.0?20u:(unsigned)lround(raw));
    if(pct>100u)pct=100u;
    fanMode.selectedSegment=1;
    fanPctLabel.stringValue=pct?[NSString stringWithFormat:@"%u%%",pct]:@"关闭";
    NSTimeInterval now=NSProcessInfo.processInfo.systemUptime;
    BOOL finalEvent=(NSApp.currentEvent && NSApp.currentEvent.type==NSEventTypeLeftMouseUp);
    if(finalEvent || now-lastFanSend>=0.15){
        if([self sendFanControl:1 pct:pct])lastFanSend=now;
    }
}
- (void)refresh:(id)sender {
    HesRgbInfo s={0};
    BOOL readOK=readState(&s);
    detail.stringValue=hesRgbDetail(readOK,s);
    const NSTimeInterval now=NSProcessInfo.processInfo.systemUptime;
    if(s.fan.sample && s.fan.sample!=fanSample){
        fanUpdated=now;
        fanSample=s.fan.sample;
    }
    const BOOL stale=now-fanUpdated>4.0;
    if(readOK && s.fan.sample && !fanSynced){
        fanSynced=YES;
        fanMode.selectedSegment=s.fan.manualMode?1:0;
        if(s.fan.manualMode){
            fanSlider.doubleValue=s.fan.manualPct;
            fanPctLabel.stringValue=s.fan.manualPct?[NSString stringWithFormat:@"%u%%",s.fan.manualPct]:@"关闭";
        }else{
            fanPctLabel.stringValue=@"自动";
        }
    }
    fanValue.stringValue=readOK?hesFanSpeed(s.fan,stale):@"暂未收到风扇读数";
    fanHistory.stringValue=readOK?hesFanHistory(s.fan,stale):@"";
    BOOL ready=readOK && s.online && s.found && s.available;
    for(NSInteger i=0;i<HesRgbZones;i++)[zones setEnabled:ready && (s.available&(1u<<i)) forSegment:i];
    off.enabled=ready && !(pending && stopping);
    canApply=ready && s.power>0 && !s.pending && !s.dark;
    apply.enabled=canApply && !pending && [self mask];
    const BOOL update=!wasReady || previousDark || lastAvailable!=s.available;
    wasReady=ready;
    previousDark=s.dark!=0;
    lastAvailable=s.available;
    source.stringValue=!ready?@"":s.confirmed==1?
        [NSString stringWithFormat:@"控制器识别到 %u 个区域",__builtin_popcount(s.available)]:
        @"使用本机六区配置";
    if(!ready){
        pending=NO;
        status.stringValue=hesRgbProgress(readOK,s);
        return;
    }
    if(pending){
        if(s.errors!=errors){status.stringValue=@"控制器没有完成请求，请重试。";pending=NO;}
        else if(!s.pending && s.acknowledged!=ack){status.stringValue=hesRgbReceipt(s,ack,serviceStart);pending=NO;}
        else if(CFAbsoluteTimeGetCurrent()>=deadline){status.stringValue=@"暂未收到应答。";pending=NO;}
        return;
    }
    if(s.lastOffFailures)status.stringValue=@"有区域未确认关闭，请再次点「全部关闭」。";
    else if(s.dark)status.stringValue=@"熄屏中，灯效暂停。";
    else if(s.asynchronousError || s.serviceError || s.transportError)status.stringValue=hesRgbReceipt(s,ack,serviceStart);
    else if(update || s.power<=0)status.stringValue=hesRgbProgress(readOK,s);
}
- (void)apply:(id)sender {
    HesRgbInfo s={0};
    BOOL clear=sender==off;
    if(!readState(&s) || !s.available || !s.found || !s.online ||
       (!clear && (s.power<=0 || pending || s.pending || s.dark)) || (clear && pending && stopping))return;
    unsigned mode=clear?HesRgbOff:(unsigned)modes.selectedSegment+1;
    unsigned value=0;
    if(mode!=HesRgbOff && mode!=HesRgbRainbow){
        NSColor *c=[color.color colorUsingColorSpace:NSColorSpace.sRGBColorSpace];
        if(!c || !isfinite(c.redComponent) || !isfinite(c.greenComponent) || !isfinite(c.blueComponent)){
            status.stringValue=@"此颜色无法转换，请重新选择颜色。";
            return;
        }
        value=(channel(c.redComponent)<<16)|(channel(c.greenComponent)<<8)|channel(c.blueComponent);
        if(!value)mode=HesRgbOff;
    }
    HesRgbRequest r={mode,clear?s.available:[self mask],value,mode>=HesRgbPulse?(unsigned)cycles.integerValue:0};
    if(!hes_rgb_valid(&r))return;
    int fd=device();
    BOOL ok=fd>=0 && write(fd,&r,sizeof r)==(ssize_t)sizeof r;
    if(fd>=0)close(fd);
    if(!ok){status.stringValue=@"请求没有送达，请稍后重试。";return;}
    stopping=clear;
    deadline=CFAbsoluteTimeGetCurrent()+(clear?16:6);
    ack=s.acknowledged;serviceStart=s.serviceAcks;errors=s.errors;pending=YES;
    status.stringValue=@"等待灯光控制器应答…";
    apply.enabled=NO;off.enabled=!clear;
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app {return YES;}
@end

int main(void){
    @autoreleasepool {
        if(getuid()!=501 || geteuid()!=501)return 1;
        NSApplication *app=NSApplication.sharedApplication;
        __attribute__((objc_precise_lifetime)) HesLighting *panel=[HesLighting new];
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        app.delegate=panel;
        [app run];
    }
    return 0;
}
