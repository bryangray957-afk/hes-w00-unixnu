// SPDX-License-Identifier: BSD-2-Clause-Patent
// Local, foreground-only inspection. No network requests by this tool,
// address lookup, preference changes, coordinate display, logging or files.
#import <AppKit/AppKit.h>
#import <CoreLocation/CoreLocation.h>
#import <IOKit/IOKitLib.h>
#include <sys/sysctl.h>
#include <math.h>

static NSString *readSysctl(const char *key){
    char value[128]={0};
    size_t n=sizeof value;
    if(sysctlbyname(key,value,&n,NULL,0) || n<2 || n>sizeof value || value[n-1])return nil;
    return [NSString stringWithUTF8String:value];
}
static id property(io_registry_entry_t node,CFStringRef key){
    if(!node)return nil;
    id value=CFBridgingRelease(IORegistryEntryCreateCFProperty(node,key,NULL,0));
    IOObjectRelease(node);
    return value;
}
static NSString *nameOfDevice(void){
    id p=property(IORegistryEntryFromPath(kIOMainPortDefault,"IODeviceTree:/product"),CFSTR("product-name"));
    if(![p isKindOfClass:NSData.class] || [p length]<2 || [p length]>96)return nil;
    NSData *d=p;
    if(((const char *)d.bytes)[d.length-1])return nil;
    return [[NSString alloc] initWithBytes:d.bytes length:d.length-1 encoding:NSUTF8StringEncoding];
}
static NSString *serialText(id value,BOOL reveal){
    if([value isKindOfClass:NSData.class]){
        NSData *bytes=value;
        if(bytes.length!=17 || ((const uint8_t *)bytes.bytes)[16]!=0)return nil;
        value=[[NSString alloc] initWithBytes:bytes.bytes length:16 encoding:NSASCIIStringEncoding];
    }
    if(![value isKindOfClass:NSString.class] || [value length]!=16 ||
        [value rangeOfCharacterFromSet:[NSCharacterSet characterSetWithCharactersInString:
            @"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"].invertedSet].location!=NSNotFound)
        return nil;
    return reveal?value:[@"••••  ••••  ••••  " stringByAppendingString:[value substringFromIndex:12]];
}
// The product and literal unit number come from the paired HES tree.
// Never display an unrelated host serial or choose between conflicting sources.
static NSString *pairedUnit(id marker,id board,id platform){
    static const char model[]="HES-W00";
    if(![marker isKindOfClass:NSData.class] || [marker length]!=sizeof model ||
       memcmp([marker bytes],model,sizeof model) || ![board isKindOfClass:NSData.class])return nil;
    NSString *value=serialText(board,YES);
    if(!value || (platform && ![value isEqualToString:serialText(platform,YES)]))return nil;
    return value;
}
static io_service_t panel(void){
    return IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("HesBacklight"));
}
static NSNumber *counts(void){
    id v=property(panel(),CFSTR("HESMotionCounts"));
    return [v isKindOfClass:NSNumber.class]?v:nil;
}
static NSString *motionText(NSNumber *before,NSNumber *after){
    if(!after)return @"没有读取到传感器状态";
    uint64_t a=before.unsignedLongLongValue,b=after.unsignedLongLongValue;
    BOOL accel=(uint32_t)b!=(uint32_t)a,gyro=(b>>32)!=(a>>32);
    NSString *yes=before?@"收到新样本":@"已上报",*no=before?@"无新样本":@"待确认";
    return [NSString stringWithFormat:@"加速度计　%@　　 陀螺仪　%@",accel?yes:no,gyro?yes:no];
}
// A stale cache entry or negative accuracy cannot establish a fresh fix.
typedef NS_ENUM(unsigned,FixResult){FixInvalid,FixCached,FixCurrent};
static FixResult classify(double stamp,double began,double now,double accuracy){
    if(!isfinite(stamp) || !isfinite(began) || !isfinite(now) || !isfinite(accuracy) ||
       accuracy<0 || began>now || stamp>now+1 || stamp<=0)return FixInvalid;
    return stamp<began || now-stamp>30?FixCached:FixCurrent;
}
@interface HesDevicePanel : NSObject<NSApplicationDelegate,CLLocationManagerDelegate>
@end
@implementation HesDevicePanel {
    NSWindow *window;
    NSTextField *serial,*motion,*result,*help;
    NSButton *toggle,*check,*test;
    NSString *unit;
    CLLocationManager *manager;
    NSTimer *timeout;
    NSUInteger attempt;
    BOOL active,requested,permissionPrompt,revealed;
    NSTimeInterval began;
}
- (NSTextField *)label:(NSString *)text y:(CGFloat)y size:(CGFloat)size {
    NSTextField *v=[NSTextField labelWithString:text];
    v.font=[NSFont systemFontOfSize:size weight:size>=17?NSFontWeightSemibold:NSFontWeightRegular];
    v.frame=NSMakeRect(28,y,512,size+10);
    [window.contentView addSubview:v];return v;
}
- (NSButton *)button:(NSString *)title y:(CGFloat)y action:(SEL)action {
    NSButton *b=[NSButton buttonWithTitle:title target:self action:action];
    b.controlSize=NSControlSizeLarge;b.frame=NSMakeRect(410,y,132,38);
    [window.contentView addSubview:b];return b;
}
- (void)updateSerial {
    NSString *s=serialText(unit,revealed);
    serial.stringValue=[@"序列号　" stringByAppendingString:s?:@"未读取到本机编号"];
    toggle.enabled=s!=nil;toggle.title=revealed?@"隐藏编号":@"显示编号";
}
- (void)toggle:(id)sender {revealed=!revealed;[self updateSerial];}
- (void)applicationDidResignActive:(NSNotification *)n {revealed=NO;[self updateSerial];}
- (void)applicationDidFinishLaunching:(NSNotification *)n {
    window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,568,410)
        styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable
        backing:NSBackingStoreBuffered defer:NO];
    window.title=@"本机与定位";window.releasedWhenClosed=NO;
    NSString *model=readSysctl("hw.model"),*chip=readSysctl("machdep.cpu.brand_string");
    [self label:[NSString stringWithFormat:@"%@　%@",nameOfDevice()?:@"本机",model?:@"型号待确认"] y:344 size:23];
    [self label:[@"芯片　" stringByAppendingString:chip?:@"未读到芯片名称"] y:312 size:15];
    id raw=property(IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("IOPlatformExpertDevice")),
                    CFSTR("IOPlatformSerialNumber"));
    id marker=property(IORegistryEntryFromPath(kIOMainPortDefault,"IODeviceTree:/chosen"),CFSTR("hes-display-model"));
    id board=property(IORegistryEntryFromPath(kIOMainPortDefault,"IODeviceTree:/"),CFSTR("hes-unit-serial"));
    unit=pairedUnit(marker,board,raw);
    serial=[self label:@"" y:276 size:15];serial.frame=NSMakeRect(28,276,370,25);
    toggle=[self button:@"显示编号" y:272 action:@selector(toggle:)];
    [self updateSerial];
    [self label:@"运动传感器" y:215 size:18];
    motion=[self label:motionText(nil,counts()) y:184 size:14];
    test=[self button:@"检测传感器" y:212 action:@selector(test:)];
    [self label:@"无线局域网定位" y:124 size:18];
    check=[self button:@"检测定位" y:121 action:@selector(check:)];
    result=[self label:@"尚未检测。请打开 Wi-Fi 并联网。" y:91 size:15];
    help=[self label:@"点击后由系统请求定位权限，只判断本次结果，不保存坐标。" y:60 size:13];
    help.textColor=NSColor.secondaryLabelColor;
    [self label:@"你可以在「系统设置 → 隐私与安全性 → 定位服务」管理授权。" y:30 size:13].textColor=NSColor.secondaryLabelColor;
    [window center];[window makeKeyAndOrderFront:nil];[NSApp activate];
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app{return YES;}
- (void)applicationWillTerminate:(NSNotification *)note{[self finish:nil];}
- (void)test:(id)sender {
    NSNumber *before=counts();
    io_service_t s=panel();
    BOOL ok=before && s && IORegistryEntrySetCFProperty(s,CFSTR("HESMotionTest"),kCFBooleanTrue)==KERN_SUCCESS;
    if(s)IOObjectRelease(s);
    if(!ok){motion.stringValue=@"运动服务尚未就绪或刚检测过，请稍后再试。";return;}
    test.enabled=NO;motion.stringValue=@"等待新的三轴样本，约需 6 秒…";
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,6*NSEC_PER_SEC),dispatch_get_main_queue(),^{
        self->motion.stringValue=motionText(before,counts());
        self->test.enabled=YES;
    });
}
- (void)finish:(NSString *)message {
    active=NO;attempt++;[timeout invalidate];timeout=nil;
    manager.delegate=nil;[manager stopUpdatingLocation];manager=nil;
    check.enabled=YES;check.title=@"检测定位";
    if(message)result.stringValue=message;
}
- (void)authorize:(CLLocationManager *)source {
    if(!active || source!=manager)return;
    switch(source.authorizationStatus){
    case kCLAuthorizationStatusNotDetermined:
        if(!permissionPrompt){
            permissionPrompt=YES;result.stringValue=@"等待你在系统弹窗中选择是否允许定位…";
            [source requestWhenInUseAuthorization];
        }
        return;
    case kCLAuthorizationStatusDenied:[self finish:@"未获定位权限或系统定位已关闭。"];return;
    case kCLAuthorizationStatusRestricted:[self finish:@"定位受系统限制。"];return;
    case kCLAuthorizationStatusAuthorizedAlways:
        if(!requested){
            requested=YES;began=NSDate.date.timeIntervalSince1970;
            result.stringValue=@"已获授权，等待系统返回本次位置…";
            source.desiredAccuracy=kCLLocationAccuracyKilometer;
            [source requestLocation];
        }
        return;
    default:[self finish:@"系统未返回可识别的授权状态。"];return;
    }
}
- (void)check:(id)sender {
    if(active){[self finish:@"已停止本次定位检测。"];return;}
    active=YES;requested=permissionPrompt=NO;
    check.title=@"停止检测";result.stringValue=@"正在检查系统定位开关…";
    const NSUInteger generation=++attempt;
    timeout=[NSTimer scheduledTimerWithTimeInterval:40 repeats:NO block:^(NSTimer *timer){
        if(self->active && generation==self->attempt)
            [self finish:self->requested?@"本次等待超时。请检查 Wi-Fi 和网络连接。":@"未能确认定位服务或授权状态。"];
    }];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        BOOL enabled=[CLLocationManager locationServicesEnabled];
        dispatch_async(dispatch_get_main_queue(),^{
            if(!self->active || generation!=self->attempt)return;
            if(!enabled){[self finish:@"系统定位服务已关闭。"];return;}
            self->manager=[CLLocationManager new];self->manager.delegate=self;
            [self authorize:self->manager];
        });
    });
}
- (void)locationManagerDidChangeAuthorization:(CLLocationManager *)source {[self authorize:source];}
- (void)locationManager:(CLLocationManager *)source didUpdateLocations:(NSArray<CLLocation *> *)locations {
    if(source!=manager || !active || !requested)return;
    BOOL cached=NO;
    NSTimeInterval now=NSDate.date.timeIntervalSince1970;
    for(CLLocation *location in locations){
        FixResult r=classify(location.timestamp.timeIntervalSince1970,began,now,location.horizontalAccuracy);
        if(r==FixCurrent){[self finish:@"定位成功，系统已返回本次的新位置。"];return;}
        if(r==FixCached)cached=YES;
    }
    [self finish:cached?@"只收到缓存位置，本次定位尚未确认。":@"没有收到有效位置，请稍后再试。"];
}
- (void)locationManager:(CLLocationManager *)source didFailWithError:(NSError *)error {
    if(source!=manager || !active)return;
    if([error.domain isEqualToString:kCLErrorDomain]){
        if(error.code==kCLErrorDenied){[self finish:@"未获定位权限或系统定位已关闭。"];return;}
        if(error.code==kCLErrorNetwork){[self finish:@"定位服务无法联网，请检查 Wi-Fi。"];return;}
        if(error.code==kCLErrorLocationUnknown){[self finish:@"系统暂时无法确定位置。"];return;}
    }
    [self finish:@"定位服务没有返回可用结果。"];
}
@end
int main(int argc,const char **argv){
    @autoreleasepool{
        if(argc==2 && !strcmp(argv[1],"--self-test")){
            NSString *example=@"0123456789ABCDEF";
            NSData *board=[NSData dataWithBytes:"0123456789ABCDEF" length:17];
            NSData *marker=[NSData dataWithBytes:"HES-W00" length:8];
            NSData *broken=[NSData dataWithBytes:"0123456789ABCDEFZ" length:17];
            NSData *embedded=[NSData dataWithBytes:"01234567\0009ABCDEF" length:17];
            return classify(104,100,105,500)!=FixCurrent || classify(99,100,105,500)!=FixCached ||
                   ![pairedUnit(marker,board,nil) isEqualToString:example] ||
                   ![pairedUnit(marker,board,board) isEqualToString:example] ||
                   ![pairedUnit(marker,board,example) isEqualToString:example] ||
                   pairedUnit(marker,board,@"0123456789ABCDEX") || pairedUnit(marker,nil,example) ||
                   pairedUnit(marker,board,@0) || pairedUnit(nil,board,example) ||
                   pairedUnit([NSData dataWithBytes:"HES-W01" length:8],board,nil) ||
                   pairedUnit(marker,broken,nil) || pairedUnit(marker,embedded,nil) ||
                   pairedUnit(marker,[board subdataWithRange:NSMakeRange(0,16)],nil) ||
                   classify(100,100,135,5)!=FixCached || classify(105,100,105,-1)!=FixInvalid ||
                   classify(125,100,105,10)!=FixInvalid || classify(101,100,105,NAN)!=FixInvalid ||
                   classify(NAN,100,105,10)!=FixInvalid || serialText(@"1234",NO)!=nil ||
                   ![serialText(example,YES) isEqualToString:example] || [serialText(example,NO) containsString:@"0123"] ||
                   ![motionText(@0,@1) containsString:@"陀螺仪　无新样本"] ||
                   ![motionText(@0,@(1ull<<32)) containsString:@"陀螺仪　收到新样本"];
        }
        NSApplication *app=NSApplication.sharedApplication;
        __attribute__((objc_precise_lifetime)) HesDevicePanel *delegate=[HesDevicePanel new];
        app.delegate=delegate;[app setActivationPolicy:NSApplicationActivationPolicyRegular];[app run];
    }
    return 0;
}
