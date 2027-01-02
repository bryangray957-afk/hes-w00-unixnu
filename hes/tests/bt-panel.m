// SPDX-License-Identifier: BSD-2-Clause-Patent
// Foundation-only model test. No application, manager or radio is opened.
#define HES_BT_MODEL_TEST 1
#include "../daily/HesBluetoothPanel.m"
#include <assert.h>

// Exercise the production timers and callbacks without opening host Bluetooth.
@interface SampleCentral : NSObject
@property(nonatomic) BOOL scanning;
@property(nonatomic) CBManagerState state;
@property(nonatomic) unsigned starts,stops;
@end
@implementation SampleCentral
- (void)scanForPeripheralsWithServices:(NSArray *)services options:(NSDictionary *)options {
    assert(!self.scanning && !services && [options[CBCentralManagerScanOptionAllowDuplicatesKey] boolValue]);
    self.starts++;self.scanning=YES;
}
- (BOOL)isScanning{return self.scanning;}
- (void)stopScan{assert(self.scanning);self.stops++;self.scanning=NO;}
@end
@interface SamplePanel:BluetoothPanel
@property(nonatomic) unsigned starts;
@end
@implementation SamplePanel
- (void)searchClassic {
    [self.finish invalidate];self.finish=nil;
    self.starts++;self.waiting=NO;
}
@end
@interface SampleButton:NSObject
@property(nonatomic,copy) NSString *title;
@property(nonatomic,getter=isEnabled) BOOL enabled;
@end
@implementation SampleButton
@end
@interface SampleDevice:NSObject
@property(nonatomic,strong) NSUUID *identifier;
@property(nonatomic,copy) NSString *name;
@end
@implementation SampleDevice
@end
static void timers(void) {
    SampleCentral *central=[SampleCentral new];
    SamplePanel *p=[SamplePanel new];
    p.scan=(id)[SampleButton new];p.scan.enabled=YES;
    p.central=(id)central;
    central.state=CBManagerStatePoweredOn;
    [p find:nil];
    assert(p.discovering && p.waiting && p.finish.valid && p.leEnd.valid && central.isScanning);
    assert(!p.starts && central.starts==1);
    NSTimer *a=p.finish,*b=p.leEnd;
    [p find:nil];
    assert(!a.valid && !b.valid && !central.isScanning && !p.discovering);
    [p find:nil];
    [a fire];[b fire];
    assert(!p.starts && p.waiting && p.leEnd.valid && central.isScanning);
    [p.finish fire];
    assert(p.starts==1 && !p.waiting && central.isScanning);
    [p finishClassic:0 aborted:NO callback:YES];
    assert(p.discovering && central.isScanning);
    SampleDevice *mouse=[SampleDevice new];mouse.identifier=NSUUID.UUID;
    NSDictionary *ad=@{CBAdvertisementDataServiceUUIDsKey:@[[CBUUID UUIDWithString:@"1812"]]};
    [p centralManager:(id)central didDiscoverPeripheral:(id)mouse advertisementData:ad RSSI:@(-41)];
    NSTimer *draw=p.redraw;
    assert(draw.valid && p.nearby.inputs==1);
    [p centralManager:(id)central didDiscoverPeripheral:(id)mouse
        advertisementData:@{CBAdvertisementDataLocalNameKey:@"Mouse"} RSSI:@(-39)];
    assert(p.redraw==draw && p.nearby.le==1 && p.nearby.inputs==1);
    [p.leEnd fire];
    assert(!p.discovering && !p.redraw && !draw.valid && !central.scanning);
    assert([p.visibleRows.firstObject[0] isEqual:@"Mouse"]);
    [p centralManager:(id)central didDiscoverPeripheral:(id)mouse
        advertisementData:@{CBAdvertisementDataLocalNameKey:@"Late"} RSSI:@(-43)];
    assert([p.nearby.rows.firstObject[0] isEqual:@"Mouse"]);
    [p find:nil];
    [p.leEnd fire];
    assert(p.discovering && p.waiting && p.finish.valid && !central.scanning);
    [p.finish fire];
    [p finishClassic:kIOReturnNotPermitted aborted:NO callback:NO];
    assert(!p.discovering && !p.nearby.rows.count && p.starts==2);
    [p find:nil];
    central.state=CBManagerStateUnauthorized;
    [p checkPower];
    assert(!p.discovering && !p.nearby && !central.scanning && !p.leEnd && !p.finish);
    assert(central.stops==4 && central.starts==4);
    assert(modelStarts==4 && modelStops==4);
}
static void preference(void) {
    SampleCentral *central=[SampleCentral new];
    SamplePanel *p=[SamplePanel new];
    p.central=(id)central;
    p.scan=(id)[SampleButton new];p.power=(id)[SampleButton new];
    central.state=CBManagerStatePoweredOn;
    modelPreference=1;
    [p checkPower];
    assert(p.scan.enabled && [p.power.title isEqual:@"关闭蓝牙"]);
    p.transition=[NSTimer timerWithTimeInterval:1 repeats:NO block:^(NSTimer *t){}];
    p.changeUntil=NSProcessInfo.processInfo.systemUptime+10;
    p.requestedOn=NO;
    [p checkPower];
    assert(p.transition && !p.scan.enabled);
    modelPreference=0;
    [p checkPower];
    assert(!p.transition && !p.scan.enabled && [p.power.title isEqual:@"打开蓝牙"]);
    central.state=CBManagerStateResetting;
    p.transition=[NSTimer timerWithTimeInterval:1 repeats:NO block:^(NSTimer *t){}];
    p.requestedOn=p.first=YES;
    modelPreference=1;
    [p checkPower];
    assert(!p.transition && !p.power.enabled && !p.scan.enabled && p.first);
    central.state=CBManagerStatePoweredOn;
    [p checkPower];
    assert(p.discovering && central.scanning && !p.first);
    [p stop];
    p.transition=[NSTimer timerWithTimeInterval:1 repeats:NO block:^(NSTimer *t){}];
    p.changeUntil=0;p.requestedOn=NO;
    [p checkPower];
    assert(!p.transition && p.scan.enabled && !p.first && !central.scanning);
    modelPreference=-1;
}
int main(void) {
    @autoreleasepool {
        timers();
        preference();
        CBUUID *hid=[CBUUID UUIDWithString:@"1812"];
        assert(advertisesInput(@{CBAdvertisementDataServiceUUIDsKey:@[hid]}));
        assert(advertisesInput(@{CBAdvertisementDataOverflowServiceUUIDsKey:@[hid]}));
        assert(advertisesInput(@{CBAdvertisementDataServiceDataKey:@{hid:[NSData data]}}));
        assert(!advertisesInput(@{CBAdvertisementDataServiceUUIDsKey:@[@"1812"]}));
        assert(!advertisesInput(@{CBAdvertisementDataServiceUUIDsKey:NSNull.null}));
        assert(!advertisesInput(@{CBAdvertisementDataServiceDataKey:@{hid:NSNull.null}}));
        assert(!advertisesInput(@{CBAdvertisementDataIsConnectable:@YES}));
        assert(!peripheralKind(4,2) && !peripheralKind(5,64));
        assert([peripheralKind(5,2) isEqual:@"游戏手柄"] && [peripheralKind(5,16) isEqual:@"键盘"]);
        assert([peripheralKind(5,32) hasPrefix:@"鼠标"] && [peripheralKind(5,48) hasPrefix:@"键盘"]);
        assert(retryInquiry(kIOReturnBusy,NO,1,0));
        assert(retryInquiry(kIOReturnSuccess,YES,1,0));
        assert(!retryInquiry(kIOReturnNotPermitted,NO,1,0));
        assert(!retryInquiry(kIOReturnBusy,NO,2,0));
        assert(!retryInquiry(kIOReturnBusy,NO,1,1));
        assert(!retryInquiry(kIOReturnSuccess,NO,1,0));
        HESClassic a=readClassic(@"30 24 6 0 1 10 3 15 1 0 0 0 0");
        HESClassic b=readClassic(@"31 25 6 0 1 10 3 15 1 0 0 0 0");
        assert(a.ok && b.ok && consistent(a,b) && !consistent(b,a));
        assert(coordinatorStop(1,NO,YES));
        assert(!coordinatorStop(1,NO,NO) && !coordinatorStop(1,YES,YES));
        assert(!coordinatorStop(kIOReturnNotPermitted,NO,YES));
        assert(!coordinatorStop(kIOReturnExclusiveAccess,NO,YES));
        assert(retryStopped(a,a,1,0) && !retryStopped(a,b,1,0));
        assert(!retryStopped(b,a,1,0) && !retryStopped(a,a,2,0));
        assert(!retryStopped(a,a,1,1) && !retryStopped(a,(HESClassic){0},1,0));
        assert([inquirySummary(a,a,NO,NO) containsString:@"未见新增"]);
        assert([inquirySummary(a,b,NO,YES) containsString:@"完成"]);
        assert([inquirySummary(a,a,NO,YES) containsString:@"未见新增"]);
        assert([inquirySummary(b,a,NO,YES) containsString:@"未收到系统"]);
        b.done=a.done;b.cancel++;
        assert(retryStopped(a,b,1,0));
        assert([inquirySummary(a,b,YES,YES) containsString:@"取消"]);
        b.results++;
        assert(retryStopped(a,b,1,0) && !retryStopped(a,b,1,1));
        assert([inquirySummary(a,b,NO,YES) containsString:@"收到报告"]);
        assert(!readClassic(@"3 2 1 0").ok && !readClassic(nil).ok);
        assert(!readClassic(@"4294967296 0 0 0 0 0 0 0 0 0 0 0 0").ok);
        assert(!readClassic(@"0 2 0 0 0 0 -1 0 0 0 0 0 0").ok);
        assert(touchReports(@9,@40,@3,@1,@2));
        assert(!touchReports(@9,@40,@3,@0,@2));
        assert(!touchReports(@9,@40,@3,@1,nil));
        assert(!touchReports(@7,@40,@3,@1,@2));
        assert(!touchReports(@9,@40,@0,@1,@2));
        assert(!touchReports(@9,@40,@3,@1,@(-1)));
        assert(effectivePower(0,CBManagerStatePoweredOn)==0);
        assert(effectivePower(1,CBManagerStatePoweredOff)==1);
        assert(effectivePower(-1,CBManagerStatePoweredOff)==0);
        assert(effectivePower(1,CBManagerStateUnauthorized)==-1);
        assert(effectivePower(0,CBManagerStateResetting)==0);
        assert(effectivePower(-1,CBManagerStateResetting)==-1);
        Nearby *found=[Nearby new];
        [found add:nil name:@"ignore" classic:NO details:@"" input:NO connectable:NO];
        assert(found.rows.count==0);
        [found add:@"same" name:nil classic:NO details:@"广播" input:NO connectable:NO];
        assert([found.rows[0][0] isEqual:@"未命名设备"]);
        [found add:@"same" name:@"\t耳机\nA " classic:NO details:@"可连接" input:NO connectable:NO];
        [found add:@"same" name:nil classic:NO details:@"可连接  -53 dBm" input:NO connectable:NO];
        assert([found.rows[0][0] isEqual:@"耳机 A"]);
        assert([found.rows[0][2] isEqual:@"可连接  -53 dBm"]);
        [found add:@"same" name:@"耳机 A" classic:YES details:@"已配对" input:NO connectable:NO];
        [found add:@"other" name:@"耳机 A" classic:YES details:@"已发现" input:NO connectable:NO];
        assert(found.classic==2 && found.le==1 && found.rows.count==3);
        for (unsigned n=0;n<1024;n++)
            [found add:@(n).stringValue name:@"  " classic:NO details:@"广播" input:NO connectable:NO];
        assert(found.rows.count==256 && found.indexes.count==256 && found.le==254);
        [found add:@"same" name:@"新版名称" classic:YES details:@"已连接" input:NO connectable:NO];
        [found add:@"same" name:@"蓝牙设备" classic:YES details:@"已连接" input:NO connectable:NO];
        assert([found.rows[1][0] isEqual:@"新版名称"] && found.classic==2);
        assert([found add:@"mouse" name:nil classic:NO details:@"可连接" input:YES connectable:YES]);
        assert([found add:@"mouse" name:@"Mouse" classic:NO details:@"广播" input:NO connectable:NO]);
        assert(![found add:@"mouse" name:@"Mouse" classic:NO details:@"广播" input:NO connectable:NO]);
        assert([found.orderedRows[0][0] isEqual:@"Mouse"] && [found.orderedRows[0][2] hasSuffix:@"可连接"]);
        assert(found.inputs==1 && found.indexes.count==256 && found.rows.count==256 && found.le==254);
        assert([found add:@"pad" name:@"Pad" classic:YES details:@"游戏手柄" input:YES connectable:YES]);
        assert(found.inputs==2 && found.indexes.count==256 && found.rows.count==256 && found.le==253);
        puts("HES Bluetooth: immediate LE, queued inquiry, stop, late names, HID priority, 256-row bound OK");
    }
}
