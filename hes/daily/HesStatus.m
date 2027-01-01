// Per-user Aqua menu. No credentials, privileged operations or network traffic.
#import <Cocoa/Cocoa.h>
#import "HesReadings.h"

static NSString *radio(NSDictionary *d,BOOL ip,NSString **icon){
    int phase=[d[@"HESWLAN"] intValue];
    unsigned flags=[d[@"HESWiFiSession"] unsignedIntValue];
    BOOL linked=phase>=20 && (flags&4);
    *icon=linked?(ip?@"wifi":@"wifi.exclamationmark"):@"wifi.slash";
    return [@"Wi-Fi　" stringByAppendingString:wireless(phase,flags,[d[@"HESAutoJoin"] unsignedIntValue],ip)];
}
static NSString *speed(NSNumber *n){
    if(!n || n.unsignedIntValue==~0u)return @"–";
    if(n.unsignedIntValue<1000)return [NSString stringWithFormat:@"%u kb/s",n.unsignedIntValue];
    return [NSString stringWithFormat:@"%.1f Mb/s",n.unsignedIntValue/1000.0];
}
static NSString *traffic(NSDictionary *d){
    if(!([d[@"HESWiFiSession"] unsignedIntValue]&4) || ![d[@"HESMHz"] unsignedIntValue])
        return @"网速　等待连接";
    return [NSString stringWithFormat:@"实时　↓ %@　↑ %@",speed(d[@"HESRxKbps"]),speed(d[@"HESTxKbps"])];
}
static NSString *linkInfo(NSDictionary *d){
    unsigned mhz=[d[@"HESMHz"] unsignedIntValue];
    if(!mhz || !([d[@"HESWiFiSession"] unsignedIntValue]&4))return @"无线链路　未连接";
    int rssi=[d[@"HESRSSI"] intValue];
    unsigned rate=[d[@"HESPhyTx100K"] unsignedIntValue];
    NSMutableString *s=[NSMutableString stringWithFormat:@"%u MHz",mhz];
    if(rssi<0 && rssi> -127)[s appendFormat:@"　%d dBm",rssi];
    if(rate)[s appendFormat:@"　发送链路 %.1f Mb/s",rate/10.0];
    return s;
}
static NSString *ambient(NSDictionary *d){
    unsigned s=[d[@"HESDisplay"] unsignedIntValue];
    if(!(s&HesDisplay))return @"亮度　等待屏幕就绪";
    NSString *mode=s&HesAutomatic?@"自动亮度":@"手动亮度";
    NSString *lux=d[@"HESLux"]?[NSString stringWithFormat:@"%@ lx",d[@"HESLux"]]:@"等待光感";
    return [NSString stringWithFormat:@"%@　%@　%u/%u%@",mode,lux,(s&HesLevelMask)+1,HesMaxLevel+1,
            (s&HesAutomatic) && d[@"HESLux"] && !(s&HesSensor)?@"　等待目标亮度":@""];
}
static BOOL problem(NSDictionary *d){
    unsigned t=[d[@"HESGoodixStage"] unsignedIntValue];
    return (t&128) || t<9;
}
static NSString *touch(NSDictionary *d){
    NSNumber *n=d[@"HESGoodixStage"];
    if(!n)return @"触控　等待驱动";
    unsigned t=n.unsignedIntValue;
    NSArray *names=@[@"等待启动",@"准备",@"启动中",@"等待桌面",@"等待画面",@"输入设备",@"控制器",@"等待读取",@"校准中",@"已校准"];
    unsigned i=t&127;
    NSString *phase=i<names.count?names[i]:@"未知";
    return [NSString stringWithFormat:@"触控　%@%@　触点报告 %@ 次",phase,(t&128)?@"停止":@"",d[@"HESInputDown"]?:@"–"];
}
static NSString *codes(NSDictionary *d){
    if(!d[@"HESGoodixStage"])return @"等待平板服务";
    NSString *frames=[d[@"HESGoodixFrames"] unsignedIntValue]==~0u?@"–":[d[@"HESGoodixFrames"] stringValue]?:@"–";
    return [NSString stringWithFormat:@"T%02X · G%03X · F%@ · USB %08X",
            [d[@"HESGoodixStage"] unsignedIntValue],[d[@"HESGoodixReason"] unsignedIntValue],frames,
            [d[@"HESUSBResult"] unsignedIntValue]];
}
#ifndef HES_STATUS_TEST
@interface HesStatus : NSObject <NSApplicationDelegate,NSMenuDelegate>
@end
@implementation HesStatus {
    NSStatusItem *item;
    NSArray<NSMenuItem *> *lines;
    NSPanel *notice;
    NSTextField *caption;
    NSTimer *refresh;
    NSString *lastIcon;
    NSTimeInterval launch;
    BOOL expanded;
}
-(void)applicationDidFinishLaunching:(NSNotification *)note {
    launch=NSProcessInfo.processInfo.systemUptime;
    item=[NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
    NSMenu *m=[[NSMenu alloc] initWithTitle:@"平板状态"];
    m.autoenablesItems=NO;
    m.delegate=self;
    for(unsigned i=0;i<9;i++){
        NSMenuItem *line=[m addItemWithTitle:@"…" action:nil keyEquivalent:@""];
        line.enabled=NO;
    }
    lines=m.itemArray;
    [m addItem:NSMenuItem.separatorItem];
    [m addItemWithTitle:@"打开平板控制…" action:@selector(open:) keyEquivalent:@""].target=self;
    item.menu=m;
    [self update];
    [self tick];
}
-(void)open:(id)sender{
    NSURL *url=[NSURL fileURLWithPath:[NSHomeDirectory() stringByAppendingPathComponent:@"Desktop/平板控制.app"]];
    [NSWorkspace.sharedWorkspace openApplicationAtURL:url configuration:NSWorkspaceOpenConfiguration.configuration
        completionHandler:nil];
}
-(void)menuWillOpen:(NSMenu *)menu {expanded=YES;[self update];[self tick];}
-(void)menuDidClose:(NSMenu *)menu {expanded=NO;[self tick];}
-(void)tick {
    NSTimeInterval age=NSProcessInfo.processInfo.systemUptime-launch;
    [refresh invalidate];
    NSTimeInterval delay=expanded?1:(age<90?3:10);
    __weak HesStatus *agent=self;
    refresh=[NSTimer timerWithTimeInterval:delay repeats:NO block:^(NSTimer *t){[agent update];[agent tick];}];
    refresh.tolerance=delay/5;
    [NSRunLoop.mainRunLoop addTimer:refresh forMode:NSRunLoopCommonModes];
}
-(void)update {
    NSDictionary *d=properties("HesBacklight");
    NSString *icon=nil;
    BOOL linked=([d[@"HESWiFiSession"] unsignedIntValue]&4)!=0;
    NSString *wifi=radio(d,linked && assigned(),&icon);
    if(![icon isEqualToString:lastIcon]){
        NSImage *img=[NSImage imageWithSystemSymbolName:icon accessibilityDescription:wifi];
        item.button.image=img;
        item.button.title=img?@"":@"Wi-Fi";
        lastIcon=icon;
    }
    item.button.toolTip=wifi;
    lines[0].title=wifi;
    lines[1].title=traffic(d);
    lines[2].title=linkInfo(d);
    lines[3].title=ambient(d);
    lines[4].title=[@"电池　" stringByAppendingString:battery(properties("AppleSmartBattery"))];
    lines[5].title=touch(d);
    lines[6].title=codes(d);
    lines[7].title=[NSString stringWithFormat:@"无线 %d · 连接 %u · 蓝牙 %d · 音频 %d",
        [d[@"HESWLAN"] intValue],[d[@"HESAutoJoin"] unsignedIntValue],
        [d[@"HESBluetooth"] intValue],[d[@"HESAudio"] intValue]];
    lines[8].title=[NSString stringWithFormat:@"光感 %d / %u · RPC %d / %d",
        [d[@"HESALSStage"] intValue],[d[@"HESALSSamples"] unsignedIntValue],
        [d[@"HESRPC"] intValue],[d[@"HESRPCReturn"] intValue]];
    // A short, click-through status panel only if Goodix has not calibrated.
    NSTimeInterval age=NSProcessInfo.processInfo.systemUptime-launch;
    if(age>=40 && age<85 && problem(d) && !( [d[@"HESDisplay"] unsignedIntValue] & HesDark )){
        if(!notice){
            notice=[[NSPanel alloc] initWithContentRect:NSMakeRect(0,0,394,206)
                styleMask:NSWindowStyleMaskNonactivatingPanel|NSWindowStyleMaskTitled
                backing:NSBackingStoreBuffered defer:NO];
            notice.title=@"平板状态 · 触控尚未就绪";
            notice.level=NSFloatingWindowLevel;
            notice.ignoresMouseEvents=YES;
            notice.hidesOnDeactivate=NO;
            caption=[NSTextField labelWithString:@""];
            caption.frame=NSMakeRect(18,12,358,179);
            caption.font=[NSFont systemFontOfSize:15];
            caption.maximumNumberOfLines=0;
            caption.cell.wraps=YES;
            [notice.contentView addSubview:caption];
            [notice center];
        }
        caption.stringValue=[[@[lines[0].title, lines[3].title, lines[4].title, lines[5].title,
            lines[6].title, lines[8].title] componentsJoinedByString:@"\n"]
            stringByAppendingString:@"\n\n此窗口会自动关闭。"];
        if(!notice.isVisible)[notice orderFrontRegardless];
    }else if(notice){
        [notice orderOut:nil]; notice=nil; caption=nil;
    }
}
@end
int main(void){
    @autoreleasepool {
        NSApplication *app=NSApplication.sharedApplication;
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
        __attribute__((objc_precise_lifetime)) HesStatus *status=[HesStatus new];
        app.delegate=status;
        [app run];
    }
    return 0;
}
#endif
