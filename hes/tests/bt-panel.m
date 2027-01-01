// SPDX-License-Identifier: BSD-2-Clause-Patent
// Foundation-only model test. No application, manager or radio is opened.
#define HES_BT_MODEL_TEST 1
#include "../daily/HesBluetoothPanel.m"
#include <assert.h>
int main(void) {
    @autoreleasepool {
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
        assert(effectivePower(0,CBManagerStateResetting)==-1);
        Nearby *found=[Nearby new];
        [found add:nil name:@"ignore" classic:NO details:@""];
        assert(found.rows.count==0);
        [found add:@"same" name:nil classic:NO details:@"广播"];
        assert([found.rows[0][0] isEqual:@"未命名设备"]);
        [found add:@"same" name:@"\t耳机\nA " classic:NO details:@"可连接"];
        [found add:@"same" name:nil classic:NO details:@"可连接  -53 dBm"];
        assert([found.rows[0][0] isEqual:@"耳机 A"]);
        assert([found.rows[0][2] isEqual:@"可连接  -53 dBm"]);
        [found add:@"same" name:@"耳机 A" classic:YES details:@"已配对"];
        [found add:@"other" name:@"耳机 A" classic:YES details:@"已发现"];
        assert(found.classic==2 && found.le==1 && found.rows.count==3);
        for (unsigned n=0;n<1024;n++)
            [found add:@(n).stringValue name:@"  " classic:NO details:@"广播"];
        assert(found.rows.count==256 && found.indexes.count==256 && found.le==254);
        [found add:@"same" name:@"新版名称" classic:YES details:@"已连接"];
        [found add:@"same" name:@"蓝牙设备" classic:YES details:@"已连接"];
        assert([found.rows[1][0] isEqual:@"新版名称"] && found.classic==2);
        puts("HES Bluetooth list: separate transports, duplicate updates, names and 256-row bound OK");
    }
}
