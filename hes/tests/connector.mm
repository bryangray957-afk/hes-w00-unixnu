// Host-side replay, without opening the registry or accessing a device.
#import "../scripts/hes-connector-labels.h"
#include <cassert>
#include <cstdio>
#include <thread>
static void accept(HesConnectorInfo s,BOOL valid=YES){
    HesConnectorInfo v{};
    NSData *data=[NSData dataWithBytes:&s length:sizeof s];
    assert(hesConnectorRead(data,&v)==valid);
    if(valid)assert(!memcmp(&s,&v,sizeof v));
}
int main(){
    @autoreleasepool {
        HesConnectorInfo info{};
        for(unsigned n=0;n<sizeof info;n++){
            assert(!hesConnectorRead([NSData dataWithBytes:&info length:n],&info));
        }
        accept(info,NO);
        info.result=0xd9010502;
        const uint32_t raw[]={0xfa22f800,0x08000001,0xfa222800,0x08000001,0x08000001};
        NSData *sample=[NSData dataWithBytes:raw length:sizeof raw];
        assert([hesConnectorDevices(info) containsString:@"D9010502"]);
        assert([hesConnectorDevices(info) containsString:@"时钟"]);
        assert([hesConnectorClocks(info,sample) containsString:@"FA22F800  08000001"]);
        for(unsigned n=0;n<sizeof raw;n++)
            assert(!hesConnectorClocks(info,[NSData dataWithBytes:raw length:n]));
        info.result=0xe6080117;
        assert(!hesConnectorClocks(info,sample));
        info.version=3;info.session=3;info.result=~0u;
        info.phase=1;accept(info,NO);info.phase=0;
        hesusb::ObservedDevice device{};
        for(unsigned code:{1u,2u,5u,6u}){
            device.post(0,0x100|code);
            info.device=0;
            assert(device.fill(info) && info.device==code);
            assert([hesConnectorCable(info) containsString:code>2?@"Gb/s":@"Mb/s"]);
            accept(info);
            assert(info.phase==1);
            for(unsigned phase=2;phase<=4;phase++){
                device.post(info.session,code|(phase<<8));
                assert(device.fill(info) && info.phase==phase && info.device==code);
                accept(info);assert([hesConnectorDevices(info) containsString:phase==2?@"允许":phase==3?@"已完成配置":@"已开启"]);
            }
            info.phase=5;accept(info,NO);
            info.session+=8;info.device=info.phase=0;
            assert(device.fill(info) && !info.device);
            assert(![hesConnectorCable(info) containsString:@"b/s"]);
        }
        device.post(info.session,6);info.session=12;
        assert(device.fill(info) && !info.device);
        info.result=0xc0108000;
        assert([hesConnectorDevices(info) containsString:@"接管时"] &&
               [hesConnectorDevices(info) containsString:@"C0108000"]);
        info.result=0xc0108810;
        assert([hesConnectorDevices(info) containsString:@"端点"]);
        info.result=0xc02d8000;
        assert([hesConnectorDevices(info) containsString:@"复位后状态"] &&
               [hesConnectorDevices(info) containsString:@"C02D8000"]);
        info.result=0xc02d8004;
        assert([hesConnectorDevices(info) containsString:@"未停稳"]);
        info.result=0xc02d8102;
        assert([hesConnectorDevices(info) containsString:@"事件队列"]);
        info.result=0xe6064180;
        assert([hesConnectorCable(info) containsString:@"停止"]);
        assert([hesConnectorDevices(info) containsString:@"E6064180"]);
        info.result=0xe60e2810;
        assert([hesConnectorDevices(info) containsString:@"批量传输端点"]);
        info.result=0xe60e2040;
        assert([hesConnectorDevices(info) containsString:@"空闲"]);
        info.result=0xe60e3002;
        assert([hesConnectorDevices(info) containsString:@"参考时钟"]);
        info.result=0xe60e3003;
        assert([hesConnectorDevices(info) containsString:@"物理通道"]);
        info.result=0xe6106307;
        assert([hesConnectorDevices(info) containsString:@"未确认停机"]);
        info.result=0xe6106315;
        assert([hesConnectorDevices(info) containsString:@"地址缓存"]);
        info.result=0xe6106325;
        assert([hesConnectorDevices(info) containsString:@"重新接管"]);
        info.result=0xe60a000c;
        assert([hesConnectorDevices(info) containsString:@"复位后未就绪"]);
        info.result=0xe60a0102;
        assert([hesConnectorDevices(info) containsString:@"旧传输队列"]);
        info.result=0xe60a0111;
        assert([hesConnectorDevices(info) containsString:@"命令未完成"]);
        info.result=0xe60a0112;
        assert([hesConnectorDevices(info) containsString:@"仍在初始化"]);
        HesUsbStop f={0xe60a0114,1,6,0,3,0x0807fu,4,2};
        NSData *stopped=[NSData dataWithBytes:&f length:sizeof f];
        assert(!hesConnectorStop(info,stopped));
        info.result=f.result;
        assert([hesConnectorStop(info,stopped) containsString:@"PIPE"]);
        assert([hesConnectorStop(info,stopped) containsString:@"主机启动未完成"]);
        for(size_t n=0;n<sizeof f;n++)
            assert(!hesConnectorStop(info,[NSData dataWithBytes:&f length:n]));
        f.display=16;
        assert(!hesConnectorStop(info,[NSData dataWithBytes:&f length:sizeof f]));
        f.display=4;f.cause=3;f.checks=0x87ffu;
        NSString *link=hesConnectorStop(info,[NSData dataWithBytes:&f length:sizeof f]);
        assert([link containsString:@"显示链路"] && [link containsString:@"主机角色"]);
        info.result=0xe60a0304;
        assert([hesConnectorDevices(info) containsString:@"映射未完成同步"]);
        info.result=~0u;
        hesusb::ObservedHost host{};
        host.post(12,0x01010302,0x0c03,0x1403);
        assert(host.fill(info));
        accept(info);
        assert([hesConnectorCable(info) containsString:@"480 Mb/s"] &&
               [hesConnectorCable(info) containsString:@"10 Gb/s"] &&
               [hesConnectorDevices(info) containsString:@"存储 1"]);
        HesConnectorInfo reversed=info;
        reversed.port1=info.port2;reversed.port2=0;
        assert([hesConnectorCable(reversed) containsString:@"USB 3"] && ![hesConnectorCable(reversed) containsString:@"USB 2"]);
        info.alt=0x2c4;accept(info);
        assert([hesConnectorDisplay(info) containsString:@"尚未确认"]);
        info.result=0xe60a000c;accept(info);
        assert([hesConnectorDisplay(info) containsString:@"OTG 通道已停止"]);
        info.result=~0u;
        info.displayStep=4;accept(info);assert([hesConnectorDisplay(info) containsString:@"平板 AUX"] &&
            ![hesConnectorDisplay(info) containsString:@"等待显示器"]);
        info.displayStep=5;accept(info);assert([hesConnectorDisplay(info) containsString:@"等待显示器响应 AUX"]);
        info.displayStep=12;accept(info);assert([hesConnectorDisplay(info) containsString:@"首帧"]);
        info.displayStep=16;accept(info,NO);
        info.displayStep=0;info.flags=256;accept(info,NO);info.flags=0;
        info.lanes=2;info.width=2560;info.height=1440;info.millihertz=59940;
        accept(info);
        assert([hesConnectorDisplay(info) containsString:@"59.94"] && [hesConnectorDisplay(info) containsString:@"等待"]);
        info.latched=1;accept(info);
        assert([hesConnectorDisplay(info) containsString:@"已接收"]);
        info.alt=0;accept(info,NO);
        info={};info.session=20;info.version=3;info.result=~0u;
        info.displayStep=5;accept(info,NO);info.displayStep=0;
        info.flags=2;accept(info);assert([hesConnectorDisplay(info) containsString:@"应答"]);
        info.flags=0;
        assert(host.fill(info) && !info.host && !info.tree && !info.port1 && !info.port2);
        assert(![hesConnectorCable(info) containsString:@"Gb/s"]);
        accept(info);
        std::thread writer([&]{
            for(unsigned i=0;i<60000;i++){
                if(i%2)host.post(20,2,0,0x1003);
                else host.post(20,1,0x0c03,0);
            }
        });
        for(unsigned i=0;i<60000;i++){
            HesConnectorInfo sample=info;
            if(!host.fill(sample) || !sample.host)continue;
            assert((sample.tree==2 && !sample.port1 && sample.port2==0x1003) ||
                   (sample.tree==1 && !sample.port2 && sample.port1==0x0c03));
        }
        writer.join();
        puts("HES live port panel, cable identity, both buses, HPD vs scanout, 60k concurrent snapshots OK");
    }
}
