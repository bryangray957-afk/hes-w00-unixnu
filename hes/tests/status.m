// Synthetic readings only. Never launch the Aqua agent on the host.
#define HES_STATUS_TEST 1
#import "../daily/HesStatus.m"
#include <assert.h>
int main(void){
    @autoreleasepool {
        NSString *icon=nil;
        assert([radio(@{},YES,&icon) containsString:@"等待设备"] && [icon isEqual:@"wifi.slash"]);
        NSDictionary *d=@{@"HESWiFiSession":@7,@"HESWLAN":@20};
        assert([radio(d,NO,&icon) containsString:@"等待 IP"] && [icon isEqual:@"wifi.exclamationmark"]);
        assert([radio(d,YES,&icon) containsString:@"已获取 IP"] && [icon isEqual:@"wifi"]);
        NSDictionary *failed=@{@"HESWiFiSession":@0,@"HESWLAN":@20,@"HESAutoJoin":@(HesJoinRejected)};
        assert([radio(failed,YES,&icon) containsString:@"认证失败"] && [icon isEqual:@"wifi.slash"]);
        assert([radio(@{@"HESWLAN":@(0xffffffffu)},YES,&icon) containsString:@"未能启动"]);
        assert([ambient(@{@"HESDisplay":@(HesDisplay|HesAutomatic)}) containsString:@"等待光感"]);
        NSDictionary *als=@{@"HESDisplay":@(HesDisplay|HesAutomatic|HesSensor|6),@"HESLux":@0};
        assert([ambient(als) isEqual:@"自动亮度　0 lx　7/17"]);
        assert([ambient(@{@"HESDisplay":@(HesDisplay|16),@"HESLux":@10}) isEqual:@"手动亮度　10 lx　17/17"]);
        assert(problem(@{}) && problem(@{@"HESGoodixStage":@8}) && !problem(@{@"HESGoodixStage":@9}));
        assert([touch(@{@"HESGoodixStage":@9,@"HESInputDown":@2}) containsString:@"触点报告 2 次"]);
        assert([traffic(@{@"HESMHz":@5180}) containsString:@"等待连接"]);
        NSDictionary *rates=@{@"HESWiFiSession":@7,@"HESRxKbps":@123456,@"HESTxKbps":@120,
            @"HESMHz":@5180,@"HESRSSI":@((unsigned)-51),@"HESPhyTx100K":@8667};
        assert([traffic(rates) isEqual:@"实时　↓ 123.5 Mb/s　↑ 120 kb/s"]);
        assert([linkInfo(rates) isEqual:@"5180 MHz　-51 dBm　发送链路 866.7 Mb/s"]);
        assert([speed(@(UINT32_MAX)) isEqual:@"–"] && [speed(@0) isEqual:@"0 kb/s"]);
        NSDictionary *stop=@{@"HESGoodixStage":@134,@"HESGoodixReason":@288,@"HESGoodixFrames":@0,@"HESUSBResult":@3};
        assert(problem(stop) && [touch(stop) containsString:@"控制器停止"]);
        assert([codes(stop) isEqual:@"T86 · G120 · F0 · USB 00000003"]);
        assert([battery(@{}) containsString:@"等待读数"]);
        struct sockaddr_in addr={.sin_family=AF_INET,.sin_addr={.s_addr=htonl(0xa9fe0001)}};
        assert(!usableAddress((struct sockaddr *)&addr));
        addr.sin_addr.s_addr=htonl(0xc0a80001);
        assert(usableAddress((struct sockaddr *)&addr));
    }
    puts("HES status menu: link, IP, ALS, dial, Goodix stages and USB codes OK");
    return 0;
}
