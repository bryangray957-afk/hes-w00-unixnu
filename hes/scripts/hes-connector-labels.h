// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#import <Foundation/Foundation.h>
#include "../usb/HesConnectorInfo.h"

static BOOL hesConnectorRead(NSData *raw,HesConnectorInfo *s){
    if(!s || ![raw isKindOfClass:NSData.class] || raw.length!=sizeof *s)return NO;
    HesConnectorInfo v;
    [raw getBytes:&v length:sizeof v];
    unsigned role=v.session&7;
    if(v.version!=3 || v.flags>255 || v.displayStep>15 || (v.displayStep && !(v.alt&0x200u)) ||
       role>5 || v.host>1 || v.latched>1 ||
       v.phase>4 || (!!v.phase!=!!v.device) ||
       (v.host && role!=4) || (!v.host && (v.tree || v.port1 || v.port2)) ||
       ((v.port1|v.port2)&~0x3c03u) ||
       (v.device && (role==1 || role>=4 || (v.device!=1 && v.device!=2 && v.device!=5 && v.device!=6))))
        return NO;
    if(v.alt && role!=4 && role!=5)return NO;
    if(v.width || v.height || v.millihertz || v.lanes || v.latched){
        if(!(v.alt&0x200u) || !v.width || !v.height || v.width>3840 || v.height>3840 ||
           !v.millihertz || v.millihertz>1000000 || (v.lanes!=1 && v.lanes!=2 && v.lanes!=4))return NO;
    }
    *s=v;
    return YES;
}
static NSString *hesPortRate(unsigned p){
    if(!(p&1))return nil;
    if(!(p&2))return @"等待启用";
    switch((p>>10)&15){
        case 1:return @"12 Mb/s";
        case 2:return @"1.5 Mb/s";
        case 3:return @"USB 2 · 480 Mb/s";
        case 4:return @"USB 3 · 5 Gb/s";
        case 5:return @"USB 3 · 10 Gb/s";
    }
    return @"速率未知";
}
static NSString *hesConnectorCable(HesConnectorInfo s){
    if(s.result!=~0u && s.result!=~1u)return @"USB 控制器已停止";
    if(s.device){
        switch(s.device){
            case 1:return @"USB 2.0 已连接   ·   480 Mb/s";
            case 2:return @"USB 全速已连接   ·   12 Mb/s";
            case 5:return @"USB 3 已连接   ·   5 Gb/s";
            case 6:return @"USB 3 已连接   ·   10 Gb/s";
        }
    }
    switch(s.session&7){
        case 1:return @"USB-C 未连接";
        case 2:return @"USB-C 供电连接   ·   暂无数据链路";
        case 3:return @"USB 设备模式   ·   等待速率协商";
        case 4:{
            if(!s.host)return @"OTG 主机   ·   暂无端口数据";
            NSString *a=hesPortRate(s.port1),*b=hesPortRate(s.port2);
            if(!a && !b)return @"OTG 主机   ·   等待外设";
            // The xHCI root-port order isn't a speed indication.
            if(a && b)return [NSString stringWithFormat:@"OTG 主机    %@    /    %@",a,b];
            return [NSString stringWithFormat:@"OTG 主机   ·   %@",a?:b];
        }
        case 5:return @"USB-C 外接显示模式";
    }
    return @"正在识别 USB-C 连接…";
}
static inline NSString *hesConnectorClocks(HesConnectorInfo s,NSData *sample){
    uint32_t words[5]={};
    if((s.result&0xffff00ffu)!=0xd9010002u || ![sample isKindOfClass:NSData.class] ||
        sample.length!=sizeof words)return nil;
    [sample getBytes:words length:sizeof words];
    return [NSString stringWithFormat:@"时钟读数  %08X  %08X  %08X  %08X  %08X",
        words[0],words[1],words[2],words[3],words[4]];
}
static NSString *hesConnectorDevices(HesConnectorInfo s){
    if(s.result!=~0u && s.result!=~1u){
        NSString *why=@"控制器未能启动";
        if((s.result&0xff00f000u)==0xc0008000u){
            const unsigned step=(s.result>>16)&255,flags=s.result&4095;
            if(step>=10 && step<32){
                if(flags&1)why=@"接管时寄存器无法读取";
                else if(flags&4)why=@"接管时控制器未停稳";
                else if(flags==0x808)why=@"接管时控制器仍在切换状态";
                else if((flags&0x800) && !(flags&0x30))why=@"接管时物理层或时钟未就绪";
                else if(flags&(8|16|32|64|256|512|1024))why=@"接管时端点或事件队列仍占用";
                else if(flags&128)why=@"接管时控制器角色不符";
                else why=@"接管时控制器状态未稳定";
            }else if(step>=33 && step<=45){
                if(flags&0x800)why=@"复位后时钟或物理层未就绪";
                else if(flags&1)why=@"复位后寄存器无法读取";
                else if(flags&(8|16|32|64|256|512|1024))why=@"复位后端点或事件队列仍占用";
                else if(flags&128)why=@"复位后控制器角色不符";
                else if(flags&4)why=@"复位后控制器未停稳";
                else why=@"复位后状态未稳定";
            }
        }
        switch(s.result>>16){
            case 0xd901:
                if((s.result&255)==2)why=@"启动时 USB 电源或时钟未就绪";
                else if((s.result&255)==3)why=@"启动时 USB 时钟状态变化";
                else why=@"启动时 USB 硬件交接未完成";
                break;
            case 0xe606:why=(s.result&0x80)?@"设备通道清理未完成":@"设备会话已结束";break;
            case 0xe607:case 0xe608:why=@"控制器复位未完成";break;
            case 0xe60a:{
                const unsigned stage=s.result&0xffffu;
                switch(stage){
                    case 8:why=@"OTG 主机初始化未就绪";break;
                    case 11:why=@"OTG 主机未停稳";break;
                    case 12:why=@"OTG 主机复位后未就绪";break;
                    case 0x101:why=@"OTG 接管前控制器仍在运行";break;
                    case 0x102:why=@"OTG 接管前仍有旧传输队列";break;
                    case 0x103:why=@"OTG 接管前控制器报错";break;
                    case 0x111:why=@"OTG 主机复位命令未完成";break;
                    case 0x112:why=@"OTG 主机复位后仍在初始化";break;
                    case 0x113:why=@"OTG 主机复位后未停稳";break;
                    case 0x114:why=@"OTG 复位期间时钟或角色变化";break;
                    case 0x115:why=@"OTG 主机复位后控制器报错";break;
                    case 0x201:why=@"OTG 接管前设备地址未释放";break;
                    case 0x202:case 0x20a:why=@"OTG 信号通道未恢复";break;
                    case 0x203:why=@"OTG 物理通道未就绪";break;
                    case 0x204:case 0x208:case 0x209:why=@"OTG 未确认地址空间归属";break;
                    case 0x205:why=@"OTG 服务或传输尚未退出";break;
                    case 0x206:why=@"OTG 地址映射未能释放";break;
                    case 0x207:why=@"OTG 未能恢复设备模式";break;
                    default:why=(stage>>8)==3?@"OTG 传输映射未完成同步":@"OTG 通道已停止";
                }
                break;
            }
            case 0xe60b:{
                const unsigned at=s.result&0xf000;
                const unsigned step=s.result&0xffff;
                if(step==0x3d0c || step==0x1004)why=@"USB 与外屏共用通道尚未释放";
                else if(step==0x350d)why=@"USB 高速通道正在复位";
                else if(step==0x3807)why=@"USB 高速时钟未停稳";
                else if(step==0x3b09)why=@"USB 通道关闭后未确认空闲";
                else if(step==0x3d03)why=@"USB 高速时钟或通道状态异常";
                else if(step==0x320e)why=@"USB 控制器未确认空闲";
                else if(at==0x1000)why=@"USB 地址或物理层未释放";
                else if(at==0x2000)why=@"USB 端点未恢复空闲";
                else if(at==0x3000)why=@"USB 高速通道未交还";
                else why=@"USB 通道切换未完成";
                break;
            }
            case 0xe60e:{
                const unsigned step=s.result&0xffff;
                if((step&0xffcf)==0x2800 && (step&0x30))why=@"批量传输端点尚未退出";
                else if((step&0xf000)==0x2000)why=@"选速前控制器未确认空闲";
                else if(step==0x3002)why=@"USB 参考时钟未就绪";
                else if(step==0x3003)why=@"USB 物理通道状态异常";
                else if(step==0x3004)why=@"USB 时钟或供电未就绪";
                else if(step==0x3005)why=@"USB 会话尚未交还";
                else if(step==0x3006)why=@"未能退出 USB 物理层挂起";
                else why=@"接口速率切换未完成";
                break;
            }
            case 0xe60c:case 0xe60d:why=@"重连检查未通过";break;
            case 0xe60f:why=@"外屏通道未释放";break;
            case 0xe611:{
                const unsigned stage=(s.result>>8)&255;
                if(stage==0x12){
                    const unsigned source=s.result&15;
                    why=source==1?@"引导端点复位超时（UTMI）":
                        source==2?@"引导端点复位超时（PIPE）":@"引导端点复位超时";
                }else if(stage==0x19)why=@"时钟切换后引导端点状态发生变化";
                else if(stage==0x17)why=@"复位后引导端点仍忙";
                else if(stage==6)why=@"复位后引导端点未通过复核";
                else why=@"引导端点未能安全交接";
                break;
            }
            case 0xe610:{
                const unsigned at=s.result&255;
                if(at==4)why=@"USB 物理层未退出省电";
                else if(at==5)why=@"USB 事件队列无法排空";
                else if(at==7)why=@"USB 控制器未确认停机";
                else if(at==8)why=@"USB 端点仍在运行";
                else if(at==0xb)why=@"USB 设备连接未能撤销";
                else if(at==0xc)why=@"复位前 USB 端点或映射仍在使用";
                else if(at==0xd || at==0x1d)why=@"USB 物理层时钟未就绪";
                else if(at==0xe)why=@"USB 设备复位超时";
                else if(at==0xf || at==0x1c)why=@"USB 设备复位后未就绪";
                else if(at==0x18)why=@"复位后 USB 队列地址异常";
                else if(at==0x19)why=@"复位后 USB 控制器未确认停机";
                else if(at==0x1a || at==0x1b)why=@"复位后 USB 队列未能关闭";
                else if(at==0x1e)why=@"复位后 USB 队列长度异常";
                else if(at==0x1f)why=@"复位后 USB 事件无法排空";
                else if(at==0x15)why=@"USB 地址缓存未完成同步";
                else if(at>=0x12 && at<=0x17)why=@"USB 地址映射未能释放";
                else if(at>=0x23)why=@"USB 重新接管未通过";
                else why=@"USB 会话未安全退出";
                break;
            }
        }
        return [NSString stringWithFormat:@"%@   ·   代码 %08X",why,s.result];
    }
    if(s.result==~1u)return @"等待 USB 控制器启动";
    if(s.phase==1)return @"已协商速率，等待电脑分配地址。";
    if(s.phase==2)return @"等待电脑允许连接并完成配置，请解锁电脑查看提示。";
    if(s.phase==3)return @"电脑已完成配置，等待选择文件传输。";
    if(s.phase==4)return @"文件传输通道已开启。";
    if(s.host){
        return [NSString stringWithFormat:@"已枚举 %u 台设备   ·   %u 个接口   ·   HID %u   ·   存储 %u",
            s.tree&255,(s.tree>>8)&255,(s.tree>>16)&255,s.tree>>24];
    }
    return @"速率为链路协商值，实际传输速度随文件和设备变化。";
}
// Read the first failure independently of the live cable. The USB
// transport is already off and a different cable may now be attached.
static NSString *hesConnectorStop(HesConnectorInfo s,NSData *bytes){
    if(((s.result>>16)!=0xe60a && s.result!=0xe60f0002) ||
       ![bytes isKindOfClass:NSData.class] || bytes.length!=sizeof(HesUsbStop))return nil;
    HesUsbStop f;
    [bytes getBytes:&f length:sizeof f];
    if(f.result!=s.result || !f.cause || f.cause>8 || f.start>14 ||
       f.display>15 || f.reset>6 || f.checks>0x1ffff || f.previous>5 || f.next>5)return nil;
    NSString *cause=@[@"",@"主机启动未完成",@"连接状态改变",@"显示链路退出",
        @"主机状态变化",@"映射异常",@"映射已失效",@"主机停止",@"主机接管前"][f.cause];
    NSString *check=@"";
    if(f.result==0xe60a0114){
        NSArray *labels=@[@"主机",@"控制器",@"通道",@"供电或总线",@"参考时钟",
            @"主时钟",@"辅助时钟",@"PIPE 时钟",@"物理层选路",@"芯片标识",@"硬件参数",@"主机角色"];
        for(unsigned i=0;i<12;i++)if(!(f.checks&(1u<<i))){check=labels[i];break;}
        if(!check.length)check=@"状态短暂变化";
    }
    return [NSString stringWithFormat:@"%@%@%@   ·   主机 %u  外屏 %u  复位 %u  (%u→%u)",
        cause,check.length?@" / ":@"",check,f.start,f.display,f.reset,f.previous,f.next];
}
static NSString *hesConnectorDisplay(HesConnectorInfo s){
    if(s.width){
        return [NSString stringWithFormat:@"外屏   %@ × %@   ·   %.2f Hz   ·   DP %u 通道   ·   %@",
            @(s.width),@(s.height),s.millihertz/1000.0,s.lanes,s.latched?@"已接收桌面帧":@"等待桌面帧"];
    }
    if(s.alt&0x200u){
        if((s.result>>16)==0xe60a && !s.displayStep)
            return @"已检测到外屏   ·   OTG 通道已停止，未确认视频输出";
        if((s.result>>16)==0xe60b)return @"已检测到外屏   ·   USB 通道释放失败，视频输出尚未启动";
        // The last step can be in progress. Only latched timings above
        // assert that the controller actually started feeding the sink.
        switch(s.displayStep){
            case 1:return @"已检测到外屏   ·   等待系统显示服务";
            case 2:case 3:return @"已检测到外屏   ·   正在启动显示接口";
            case 4:return @"已检测到外屏   ·   平板 AUX 通道尚未接通";
            case 5:return @"已检测到外屏   ·   等待显示器响应 AUX";
            case 6:return @"已检测到外屏   ·   正在读取显示器信息";
            case 7:case 8:return @"已检测到外屏   ·   正在匹配显示模式";
            case 9:case 10:case 11:return @"已检测到外屏   ·   正在建立视频链路";
            case 12:return @"外屏链路已建立   ·   等待首帧输出";
            case 13:return @"外屏链路中断   ·   等待重新连接";
            case 14:return @"外屏画面更新超时";
            case 15:return @"外屏输出已停止";
            default:return @"已检测到外屏   ·   尚未确认扫描时序";
        }
    }
    if(s.alt)return @"DisplayPort 已就绪   ·   等待显示器";
    if(s.flags&2u)return @"尚未收到外接显示服务应答";
    if((s.session&7)==2 && (s.flags&1u))return @"已连接 USB-C   ·   尚未收到视频信号";
    return @"尚未检测到外接显示器";
}
