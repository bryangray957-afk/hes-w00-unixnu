// SPDX-License-Identifier: BSD-2-Clause-Patent
// On-demand, user-session discovery. No UART access, direct plist edits,
// background scanning, export of device identities or automatic pairing.
#import <AppKit/AppKit.h>
#import <CoreBluetooth/CoreBluetooth.h>
#import <IOBluetooth/IOBluetooth.h>
#import <IOBluetoothUI/IOBluetoothUI.h>
#import <IOKit/IOKitLib.h>
#include <dlfcn.h>

static BOOL onTablet(void) {
    io_service_t panel=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("HesBacklight"));
    if (!panel) return NO;
    IOObjectRelease(panel);
    return YES;
}

static id property(io_service_t device,CFStringRef name) {
    return CFBridgingRelease(IORegistryEntryCreateCFProperty(device,name,kCFAllocatorDefault,0));
}

// The HID stack may consume or relocate digitizer properties. In that
// case also accept live, successful input from our own built-in panel.
static BOOL touchReports(id stage,id frames,id downs,id paired,id ups) {
    for (id n in @[stage?:NSNull.null,frames?:NSNull.null,downs?:NSNull.null,
                   paired?:NSNull.null,ups?:NSNull.null])
        if (![n isKindOfClass:NSNumber.class] || [n longLongValue]<=0 ||
            [n unsignedLongLongValue]>=UINT32_MAX) return NO;
    return [stage unsignedIntValue]==9 && [paired unsignedIntValue]==1;
}

static BOOL integratedTouch(void) {
    io_service_t panel=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("HesBacklight"));
    if (panel) {
        BOOL ready=touchReports(property(panel,CFSTR("HESGoodixStage")),
            property(panel,CFSTR("HESGoodixFrames")),property(panel,CFSTR("HESInputDown")),
            property(panel,CFSTR("HESInputPaired")),property(panel,CFSTR("HESInputUp")));
        IOObjectRelease(panel);
        if (ready) return YES;
    }
    io_iterator_t devices=0;
    if (IOServiceGetMatchingServices(kIOMainPortDefault,IOServiceMatching("NativeHidInput"),&devices)!=KERN_SUCCESS)
        return NO;
    io_service_t device;
    BOOL ok=NO;
    while (!ok && (device=IOIteratorNext(devices))) {
        ok=[property(device,CFSTR("Built-In")) isEqual:@YES] &&
           [property(device,CFSTR("DisplayIntegrated")) isEqual:@YES] &&
           [property(device,CFSTR("PrimaryUsagePage")) isEqual:@13] &&
           [property(device,CFSTR("PrimaryUsage")) isEqual:@4] &&
           [property(device,CFSTR("Product")) isEqual:@"HONOR WIN Pad Touch"] &&
           [property(device,CFSTR("Transport")) isEqual:@"SPI"];
        IOObjectRelease(device);
    }
    IOObjectRelease(devices);
    return ok;
}

// Optional system preference entry point, as used by blueutil. Availability
// is OS-dependent. Check the system switch separately from LE readiness.
typedef void (*PowerRequest)(int);
static PowerRequest powerRequest(void) {
    return (PowerRequest)dlsym(RTLD_DEFAULT,"IOBluetoothPreferenceSetControllerPowerState");
}
static int controllerPower(void) {
    typedef int (*PowerRead)(void);
    PowerRead readState=(PowerRead)dlsym(RTLD_DEFAULT,"IOBluetoothPreferenceGetControllerPowerState");
    int value=readState?readState():-1;
    return (value==0 || value==1)?value:-1;
}
static int effectivePower(int pref,CBManagerState state) {
    if (state==CBManagerStateUnsupported || state==CBManagerStateUnauthorized ||
        state==CBManagerStateResetting || state==CBManagerStateUnknown) return -1;
    if (pref==0 || pref==1) return pref;
    return state==CBManagerStatePoweredOn?1:state==CBManagerStatePoweredOff?0:-1;
}

static BOOL retryInquiry(IOReturn result,BOOL aborted,unsigned tries,unsigned found){
    // IOBluetooth throttles consecutive requests. One delayed retry on
    // a shared inquiry, never retry denial, manual cancellation or a hit.
    return tries==1 && !found && (result==kIOReturnBusy || result==kIOReturnNotReady ||
           result==kIOReturnExclusiveAccess || (aborted && result==kIOReturnSuccess));
}

// IOPlatformExpert carries transport counters for *all* clients. A
// shared inquiry can finish without a start callback for this process.
// Never use a broadcast, a previous scan or a counter reset as a hit.
typedef struct {
    unsigned query,done,cancel,results;
    BOOL ok;
} HESClassic;
static HESClassic readClassic(id raw){
    HESClassic none={0};
    if (![raw isKindOfClass:NSString.class] || [raw length]>142) return none;
    NSArray<NSString *> *fields=[raw componentsSeparatedByString:@" "];
    if (fields.count!=13) return none;
    unsigned v[13];
    for (NSUInteger i=0;i<fields.count;++i) {
        NSString *part=fields[i];
        if (!part.length || part.length>10) return none;
        uint64_t value=0;
        for (NSUInteger j=0;j<part.length;++j) {
            unichar c=[part characterAtIndex:j];
            if (c<'0' || c>'9') return none;
            value=value*10+(c-'0');
        }
        if (value>UINT32_MAX) return none;
        v[i]=(unsigned)value;
    }
    return (HESClassic){v[0],v[1],v[2],v[3],YES};
}
static HESClassic controllerClassic(void) {
    io_service_t service=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("IOPlatformExpert"));
    if (!service) return (HESClassic){0};
    HESClassic result=readClassic(property(service,CFSTR("HESBtClassic")));
    IOObjectRelease(service);
    return result;
}
static BOOL consistent(HESClassic a,HESClassic b){
    return a.ok && b.ok && b.query>=a.query && b.done>=a.done &&
        b.cancel>=a.cancel && b.results>=a.results;
}
// On 26C5035r, -[IOBluetoothDeviceInquiry inquiryStateChanged:NO]
// dispatches deviceInquiryComplete:error:aborted: with (1, NO). This
// value is local to that callback. A synchronous start error of 1 is
// still an error, as are permission failures and HCI return codes.
static BOOL coordinatorStop(IOReturn result,BOOL aborted,BOOL fromDelegate){
    return fromDelegate && !aborted && result==1;
}
static BOOL retryStopped(HESClassic a,HESClassic b,unsigned tries,unsigned found){
    if(tries!=1 || found || !consistent(a,b))return NO;
    // One deferred rejoin if we lost a shared inquiry, missed its start
    // or received hardware results but no IOBluetoothDevice callback.
    return b.query==a.query || b.done==a.done || b.cancel>a.cancel || b.results>a.results;
}
static NSString *inquirySummary(HESClassic a,HESClassic b,BOOL started,BOOL timedOut){
    if (consistent(a,b)) {
        if (b.results>a.results) return @"    控制器收到报告，系统未列出配件";
        if (b.query>a.query) {
            if (b.done>a.done) return @"    经典查询完成，无报告";
            if (b.cancel>a.cancel) return @"    经典查询被取消";
            return @"    控制器已收到查询请求";
        }
        if (!started) return @"    未见新增经典查询";
    }
    if (timedOut) return started?@"    经典查询超时":@"    未收到系统查询回调";
    return @"    查询结束，未发现配件";
}

static NSString *displayName(NSString *input) {
    NSString *s=[[input componentsSeparatedByCharactersInSet:NSCharacterSet.controlCharacterSet]
                    componentsJoinedByString:@" "];
    s=[s stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    return s.length?s:@"未命名设备";
}

@interface Nearby : NSObject
@property(nonatomic,strong) NSMutableArray<NSArray<NSString *> *> *rows;
@property(nonatomic,strong) NSMutableDictionary<NSString *,NSNumber *> *indexes;
@property(nonatomic) unsigned le, classic;
@end
@implementation Nearby
- (instancetype)init {
    if ((self=[super init])) {
        self.rows=[NSMutableArray array];
        self.indexes=[NSMutableDictionary dictionary];
    }
    return self;
}
- (void)add:(NSString *)identity name:(NSString *)name classic:(BOOL)br details:(NSString *)details {
    if (!identity.length) return;
    NSString *key=[(br?@"b":@"l") stringByAppendingString:identity];
    NSNumber *existing=self.indexes[key];
    if (!existing && self.rows.count>=256) return;
    NSUInteger idx=existing?existing.unsignedIntegerValue:self.rows.count;
    if (!existing) {
        self.indexes[key]=@(idx);
        if (br) self.classic++; else self.le++;
    }
    NSString *label=displayName(name);
    if (existing && ([label isEqual:@"未命名设备"] || [label isEqual:@"蓝牙设备"] ||
                     [label isEqual:@"Bluetooth Device"])) label=self.rows[idx][0];
    self.rows[idx]=@[label,br?@"经典蓝牙":@"低功耗",details];
}
@end

@interface BluetoothPanel : NSObject <NSApplicationDelegate,NSWindowDelegate,NSTableViewDelegate,
    NSTableViewDataSource,CBCentralManagerDelegate,IOBluetoothDeviceInquiryDelegate>
@property(nonatomic,strong) NSWindow *window;
@property(nonatomic,strong) NSTextField *stateLabel,*countLabel,*note;
@property(nonatomic,strong) NSButton *power,*scan,*pair;
@property(nonatomic,strong) NSTableView *table;
@property(nonatomic,strong) CBCentralManager *central;
@property(nonatomic,strong) IOBluetoothDeviceInquiry *inquiry;
@property(nonatomic,strong) NSMapTable<IOBluetoothDevice *,NSString *> *classicIDs;
@property(nonatomic,strong) NSTimer *finish,*transition;
@property(nonatomic,strong) Nearby *nearby;
@property(nonatomic) BOOL first,discovering,requestedOn,classicStarted,waiting;
@property(nonatomic) unsigned classicTries;
@property(nonatomic) HESClassic beforeInquiry;
@property(nonatomic,copy) NSString *classicStatus;
@property(nonatomic) NSTimeInterval changeUntil;
@end

@implementation BluetoothPanel
- (NSTextField *)label:(NSString *)text frame:(NSRect)frame {
    NSTextField *v=[NSTextField labelWithString:text];
    v.frame=frame;
    v.lineBreakMode=NSLineBreakByTruncatingTail;
    [self.window.contentView addSubview:v];
    return v;
}
- (NSButton *)button:(NSString *)title action:(SEL)action frame:(NSRect)frame {
    NSButton *v=[NSButton buttonWithTitle:title target:self action:action];
    v.frame=frame;
    [self.window.contentView addSubview:v];
    return v;
}
- (void)applicationDidFinishLaunching:(NSNotification *)n {
    self.window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,558,420)
        styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable
        backing:NSBackingStoreBuffered defer:NO];
    self.window.releasedWhenClosed=NO;
    self.window.delegate=self;
    self.window.title=@"蓝牙设备";
    self.stateLabel=[self label:@"正在读取系统状态…" frame:NSMakeRect(22,365,322,29)];
    self.stateLabel.font=[NSFont systemFontOfSize:19 weight:NSFontWeightSemibold];
    self.power=[self button:@"蓝牙开关" action:@selector(changePower:) frame:NSMakeRect(403,363,137,34)];
    self.scan=[self button:@"搜索附近" action:@selector(find:) frame:NSMakeRect(414,14,126,34)];
    self.pair=[self button:@"系统配对助理…" action:@selector(pairing:) frame:NSMakeRect(16,14,147,34)];
    [self button:@"系统设置…" action:@selector(settings:) frame:NSMakeRect(168,14,113,34)];
    self.power.enabled=self.scan.enabled=self.pair.enabled=NO;
    self.countLabel=[self label:@"" frame:NSMakeRect(22,339,511,21)];
    self.note=[self label:@"配件需进入配对模式。低功耗广播不一定支持系统配对。" frame:NSMakeRect(22,58,514,23)];
    self.note.textColor=NSColor.secondaryLabelColor;
    NSScrollView *scroll=[[NSScrollView alloc] initWithFrame:NSMakeRect(21,91,516,239)];
    scroll.hasVerticalScroller=YES;
    scroll.borderType=NSBezelBorder;
    self.table=[[NSTableView alloc] initWithFrame:scroll.bounds];
    self.table.rowHeight=29;
    self.table.usesAlternatingRowBackgroundColors=YES;
    for (NSArray *col in @[@[@"设备名称",@242],@[@"类型",@98],@[@"广播信息",@147]]) {
        NSTableColumn *column=[[NSTableColumn alloc] initWithIdentifier:col[0]];
        column.width=[col[1] doubleValue];
        column.title=col[0];
        [self.table addTableColumn:column];
    }
    self.table.delegate=self;
    self.table.dataSource=self;
    self.table.selectionHighlightStyle=NSTableViewSelectionHighlightStyleNone;
    scroll.documentView=self.table;
    [self.window.contentView addSubview:scroll];
    [self.window center];
    [self.window makeKeyAndOrderFront:nil];
    [NSApp activate];
    self.first=YES;
    self.central=[[CBCentralManager alloc] initWithDelegate:self queue:nil
        options:@{CBCentralManagerOptionShowPowerAlertKey:@NO}];
}
- (NSInteger)numberOfRowsInTableView:(NSTableView *)view {return (NSInteger)self.nearby.rows.count;}
- (NSView *)tableView:(NSTableView *)view viewForTableColumn:(NSTableColumn *)column row:(NSInteger)row {
    NSTextField *field=[view makeViewWithIdentifier:column.identifier owner:self];
    if (!field) {
        field=[NSTextField labelWithString:@""];
        field.identifier=column.identifier;
        field.lineBreakMode=NSLineBreakByTruncatingTail;
    }
    field.stringValue=self.nearby.rows[(NSUInteger)row][[view.tableColumns indexOfObject:column]];
    return field;
}
- (void)refresh {
    [self.table reloadData];
    self.countLabel.stringValue=[NSString stringWithFormat:@"%@    经典蓝牙 %u    低功耗 %u%@",
        self.discovering?(self.waiting?@"等待系统…":self.inquiry?@"搜索配件…":@"搜索低功耗…"):@"本次搜索",
        self.nearby.classic,self.nearby.le,self.classicStatus?:@""];
}
- (void)stop {
    self.discovering=NO;
    self.waiting=NO;
    [self.finish invalidate];self.finish=nil;
    if (self.central.isScanning) [self.central stopScan];
    if (self.inquiry) {
        self.inquiry.delegate=nil;
        [self.inquiry stop];
        self.inquiry=nil;
    }
    self.classicIDs=nil;
    self.scan.title=@"重新搜索";
    [self refresh];
}
- (void)updateState {
    CBManagerState state=self.central.state;
    int power=effectivePower(controllerPower(),state);
    BOOL on=power==1 && state==CBManagerStatePoweredOn;
    self.scan.enabled=on && !self.transition;
    self.pair.enabled=self.scan.enabled;
    self.power.enabled=power>=0 && powerRequest()!=NULL && !self.transition;
    self.power.title=power==1?@"关闭蓝牙":@"打开蓝牙";
    switch (state) {
        case CBManagerStatePoweredOn:self.stateLabel.stringValue=@"蓝牙已开启";break;
        case CBManagerStatePoweredOff:self.stateLabel.stringValue=@"蓝牙已关闭";break;
        case CBManagerStateUnauthorized:self.stateLabel.stringValue=@"蓝牙访问未获许可";break;
        case CBManagerStateUnsupported:self.stateLabel.stringValue=@"系统未提供蓝牙服务";break;
        case CBManagerStateResetting:self.stateLabel.stringValue=@"控制器正在重新连接…";break;
        default:self.stateLabel.stringValue=@"正在等待系统蓝牙服务…";break;
    }
    if (power==0 && state==CBManagerStatePoweredOn)
        self.stateLabel.stringValue=@"系统开关已关，低功耗仍可用";
    if (power==1 && state==CBManagerStatePoweredOff)
        self.stateLabel.stringValue=@"系统开关已开，等待蓝牙服务";
    if (state==CBManagerStateUnauthorized)
        self.note.stringValue=@"请在“隐私与安全性 → 蓝牙”允许此次访问，再重新打开窗口。";
}
- (void)checkPower {
    int power=effectivePower(controllerPower(),self.central.state);
    BOOL on=power==1 && self.central.state==CBManagerStatePoweredOn;
    if (self.transition) {
        BOOL changed=power==(int)self.requestedOn &&
            (!self.requestedOn || self.central.state==CBManagerStatePoweredOn);
        if (changed || NSProcessInfo.processInfo.systemUptime>=self.changeUntil) {
            [self.transition invalidate];self.transition=nil;
            self.note.stringValue=changed?@"系统已确认新的开关状态。":@"系统未切换蓝牙开关，当前状态已保留。";
        }
    }
    if (!on) {self.nearby=nil;self.classicStatus=nil;[self stop];}
    [self updateState];
    if (on && self.first && !self.transition) {self.first=NO;[self find:nil];}
}
- (void)centralManagerDidUpdateState:(CBCentralManager *)central {
    if (central==self.central) [self checkPower];
}
- (void)applicationDidBecomeActive:(NSNotification *)n {
    if (self.central && !self.transition) [self checkPower];
}
- (void)startPeripheralScan {
    if (!self.discovering || self.transition || self.central.state!=CBManagerStatePoweredOn) {
        [self stop];return;
    }
    [self.finish invalidate];
    [self.central scanForPeripheralsWithServices:nil options:@{CBCentralManagerScanOptionAllowDuplicatesKey:@NO}];
    [self refresh];
    __weak BluetoothPanel *weakSelf=self;
    self.finish=[NSTimer scheduledTimerWithTimeInterval:6 repeats:NO block:^(NSTimer *t){
        if (t==weakSelf.finish) [weakSelf stop];
    }];
}
- (void)rememberClassic:(IOBluetoothDevice *)device {
    if(!device)return;
    NSString *detail=device.isPaired?@"已配对":device.deviceClassMajor==4?@"音频或视频配件":@"已发现";
    // An object can arrive before its display address or name. Keep a
    // session-local identity so a later name update replaces the same row.
    NSString *key=[self.classicIDs objectForKey:device];
    if(!key){
        key=device.addressString;
        if(!key.length)key=NSUUID.UUID.UUIDString;
        if(self.classicIDs.count<256)[self.classicIDs setObject:key forKey:device];
    }
    [self.nearby add:key name:device.name classic:YES details:detail];
}
- (void)collectClassic {
    for (IOBluetoothDevice *device in [self.inquiry foundDevices]) [self rememberClassic:device];
}
- (void)find:(id)sender {
    if (self.discovering) {[self stop];return;}
    if (!self.scan.enabled) return;
    self.nearby=[Nearby new];self.discovering=YES;self.classicStatus=nil;self.classicTries=0;
    self.classicIDs=[NSMapTable mapTableWithKeyOptions:NSPointerFunctionsStrongMemory |
                      NSPointerFunctionsObjectPointerPersonality valueOptions:NSPointerFunctionsStrongMemory];
    self.beforeInquiry=controllerClassic();
    self.note.stringValue=@"配件需进入配对模式。低功耗广播不一定支持系统配对。";
    self.scan.title=@"停止搜索";
    [self searchClassic];
}
- (void)finishClassic:(IOReturn)error aborted:(BOOL)aborted callback:(BOOL)fromDelegate {
    [self.finish invalidate];self.finish=nil;
    if (!self.discovering) return;
    HESClassic after=controllerClassic();
    BOOL stopped=coordinatorStop(error,aborted,fromDelegate);
    if (retryInquiry(error,aborted,self.classicTries,self.nearby.classic) ||
        (stopped && retryStopped(self.beforeInquiry,after,self.classicTries,self.nearby.classic))) {
        self.waiting=YES;
        [self refresh];
        __weak BluetoothPanel *weakSelf=self;
        self.finish=[NSTimer scheduledTimerWithTimeInterval:4 repeats:NO block:^(NSTimer *t){
            BluetoothPanel *p=weakSelf;
            if(t==p.finish && p.waiting && p.discovering)[p searchClassic];
        }];
        return;
    }
    if (self.nearby.classic) self.classicStatus=nil;
    else if (stopped || error==kIOReturnTimeout)
        self.classicStatus=inquirySummary(self.beforeInquiry,after,self.classicStarted,!stopped);
    else if (error!=kIOReturnSuccess)
        self.classicStatus=[NSString stringWithFormat:@"    查询错误 %08X",(unsigned)error];
    else if (aborted) self.classicStatus=@"    系统中止查询";
    else self.classicStatus=inquirySummary(self.beforeInquiry,after,self.classicStarted,NO);
    [self startPeripheralScan];
}
- (void)armInquiryTimeout:(NSTimeInterval)seconds {
    [self.finish invalidate];
    __weak BluetoothPanel *weakSelf=self;
    self.finish=[NSTimer scheduledTimerWithTimeInterval:seconds repeats:NO block:^(NSTimer *t){
        BluetoothPanel *p=weakSelf;
        if(t!=p.finish || !p.inquiry || !p.discovering)return;
        [p collectClassic];
        p.inquiry.delegate=nil;[p.inquiry stop];p.inquiry=nil;
        [p finishClassic:kIOReturnTimeout aborted:NO callback:NO];
    }];
}
- (void)deviceInquiryStarted:(IOBluetoothDeviceInquiry *)sender {
    if(sender!=self.inquiry || !self.discovering)return;
    self.classicStarted=YES;
    [self armInquiryTimeout:24];
}
- (void)searchClassic {
    [self.finish invalidate];self.finish=nil;
    self.waiting=NO;self.classicStarted=NO;
    if (!self.discovering || self.transition || self.central.state!=CBManagerStatePoweredOn){
        [self stop];return;
    }
    ++self.classicTries;
    // Give classic inquiry a complete window before this process adds
    // its own LE scan. Only bluetoothd controls other clients' activity.
    self.inquiry=[IOBluetoothDeviceInquiry inquiryWithDelegate:self];
    self.inquiry.searchType=kIOBluetoothDeviceSearchClassic;
    self.inquiry.inquiryLength=10;
    // Let IOBluetooth request remote names *after* inquiry. Do not issue
    // a remote name request from a delegate callback or take over the UART.
    self.inquiry.updateNewDeviceNames=YES;
    [self refresh];
    IOBluetoothDeviceInquiry *pending=self.inquiry;
    IOReturn result=pending?[pending start]:kIOReturnNoMemory;
    if(pending!=self.inquiry || !self.discovering)return;
    if(result!=kIOReturnSuccess) {
        self.inquiry.delegate=nil;self.inquiry=nil;
        [self finishClassic:result aborted:NO callback:NO];return;
    }
    // IOBluetooth can defer the start behind other clients. Do not tear
    // down a queued inquiry on the same deadline used for an active one.
    if (!self.classicStarted) [self armInquiryTimeout:48];
}
- (void)centralManager:(CBCentralManager *)central didDiscoverPeripheral:(CBPeripheral *)p
     advertisementData:(NSDictionary *)data RSSI:(NSNumber *)rssi {
    if (!self.discovering || central!=self.central || !central.isScanning) return;
    NSString *detail=[data[CBAdvertisementDataIsConnectable] boolValue]?@"可连接":@"广播";
    if (rssi.integerValue<0 && rssi.integerValue>=-127)
        detail=[detail stringByAppendingFormat:@"  %@ dBm",rssi];
    [self.nearby add:p.identifier.UUIDString name:data[CBAdvertisementDataLocalNameKey]?:p.name
             classic:NO details:detail];
    [self refresh];
}
- (void)deviceInquiryDeviceFound:(IOBluetoothDeviceInquiry *)sender device:(IOBluetoothDevice *)d {
    if (sender!=self.inquiry || !self.discovering) return;
    [self rememberClassic:d];
    [self refresh];
}
- (void)deviceInquiryDeviceNameUpdated:(IOBluetoothDeviceInquiry *)sender
                               device:(IOBluetoothDevice *)device devicesRemaining:(uint32_t)left {
    [self deviceInquiryDeviceFound:sender device:device];
}
- (void)deviceInquiryComplete:(IOBluetoothDeviceInquiry *)sender error:(IOReturn)error aborted:(BOOL)aborted {
    if (sender!=self.inquiry || !self.discovering) return;
    [self collectClassic];
    sender.delegate=nil;self.inquiry=nil;
    [self finishClassic:error aborted:aborted callback:YES];
}
- (void)settings:(id)sender {
    [self stop];
    NSString *url=self.central.state==CBManagerStateUnauthorized?
        @"x-apple.systempreferences:com.apple.preference.security?Privacy_Bluetooth":
        @"x-apple.systempreferences:com.apple.BluetoothSettings";
    if (![NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:url]])
        self.note.stringValue=@"请在系统设置中打开蓝牙。";
}
- (void)pairing:(id)sender {
    if (!self.pair.enabled) return;
    [self stop];
    IOBluetoothPairingController *pair=[IOBluetoothPairingController pairingController];
    if (pair) [pair runModal];else [self settings:nil];
}
- (void)changePower:(id)sender {
    if (!self.power.enabled || !powerRequest() || !onTablet()) return;
    int power=effectivePower(controllerPower(),self.central.state);
    if (power<0) {[self updateState];return;}
    BOOL on=power==0;
    if (!on) {
        if (!integratedTouch()) {
            self.note.stringValue=@"未确认内置触屏可用，已保留蓝牙连接。";
            return;
        }
        NSAlert *warning=[NSAlert new];
        warning.messageText=@"关闭蓝牙？";
        warning.informativeText=@"已连接的蓝牙键盘、鼠标和耳机会断开。请确认可以用平板触屏继续操作。";
        [warning addButtonWithTitle:@"取消"];
        [warning addButtonWithTitle:@"关闭蓝牙"];
        if ([warning runModal]!=NSAlertSecondButtonReturn || !integratedTouch() ||
            effectivePower(controllerPower(),self.central.state)!=1) return;
    }
    [self stop];
    self.requestedOn=on;
    self.first=on;
    __weak BluetoothPanel *weakSelf=self;
    self.changeUntil=NSProcessInfo.processInfo.systemUptime+10;
    self.transition=[NSTimer scheduledTimerWithTimeInterval:0.25 repeats:YES
        block:^(NSTimer *t){[weakSelf checkPower];}];
    [self updateState];
    self.note.stringValue=@"正在等待系统确认…";
    powerRequest()(on?1:0);
}
- (void)windowWillClose:(NSNotification *)notification {
    [self.transition invalidate];
    self.central.delegate=nil;
    [self stop];
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)sender {return YES;}
@end

#ifndef HES_BT_MODEL_TEST
int main(void) {
    @autoreleasepool {
        if (!onTablet())return 1;
        NSApplication *app=[NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        __attribute__((objc_precise_lifetime)) BluetoothPanel *panel=[BluetoothPanel new];
        app.delegate=panel;
        [app run];
        return 0;
    }
}
#endif
