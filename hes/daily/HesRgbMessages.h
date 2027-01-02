// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#import <Foundation/Foundation.h>
#include "HesRgbAbi.h"

static NSString *hesFanSpeed(HesFanReadout f,BOOL stale){
    if(!f.sample)return @"等待风扇读数";
    if(stale)return @"风扇读数未更新";
    if(f.fault){
        NSArray *why=@[@"",@"通道未就绪",@"控制器占用",@"引脚配置失败",@"调速失败",
                      @"转速反馈中断",@"转速过低",@"转速过高",@"温度读数过期",@"未确认停止"];
        NSString *reason=f.fault<why.count?why[f.fault]:@"未知状态";
        return [NSString stringWithFormat:@"%@  ·  通道 %u / %u",reason,f.route,f.stage];
    }
    if(f.manualMode){
        if(f.temp>=745){
            if(f.rpm<0)return [NSString stringWithFormat:@"高温保护接管 · 目标 %u RPM",f.target];
            return [NSString stringWithFormat:@"高温保护接管 · 实测 %d RPM",f.rpm];
        }
        if(!f.manualPct)return @"手动关闭";
        const unsigned pct=f.duty?:f.manualPct;
        if(f.rpm<0)return [NSString stringWithFormat:@"手动 %u%% · 等待反馈",pct];
        return [NSString stringWithFormat:@"手动 %u%% · 实测 %d RPM",pct,f.rpm];
    }
    if(!f.target)return f.temp<0?@"暂未收到温度":@"当前无需启动";
    if(f.rpm<0)return [NSString stringWithFormat:@"目标 %u RPM  ·  等待反馈",f.target];
    return [NSString stringWithFormat:@"目标 %u RPM  ·  最近实测 %d RPM",f.target,f.rpm];
}
static NSString *hesFanHistory(HesFanReadout f,BOOL stale){
    NSString *peak=f.bestRpm?[NSString stringWithFormat:@"本次开机实测最高 %u RPM",f.bestRpm]:
        @"本次开机尚无有效转速记录";
    if(!f.sample || stale || f.temp<0 || f.temp>1250)return peak;
    return [NSString stringWithFormat:@"芯片最高测点 %.1f °C  ·  %@",f.temp/10.0,peak];
}
static NSString *hesRgbProgress(BOOL readOK,HesRgbInfo s){
    if(!readOK)return @"暂时无法连接本机灯效驱动。";
    if(s.routes!=7)return @"灯效通信端口未就绪。";
    if(!s.power)return @"正在确认灯效供电，暂不能点亮。";
    if(s.power<0)return [NSString stringWithFormat:@"灯效供电未确认（%d），暂不能点亮。",s.power];
    if(!s.online){
        if(s.rpcStage<0)return [NSString stringWithFormat:@"传感器服务启动失败（%d / %d）。",s.rpcStage,s.rpcResult];
        if(s.rpcStage==2)return @"正在等信号处理器完成服务注册。";
        if(s.rpcStage==9)return @"通信已就绪，正在等待传感器服务上线。";
        return @"正在连接传感器服务。";
    }
    if(!s.registry && !s.lookups)return @"正在等待原厂传感器注册表。";
    if(!s.found){
        if(s.lookups>=4)return @"未发现机身灯光，仍在监听服务上线。";
        return @"正在查找机身灯光控制器。";
    }
    if(s.confirmed==1 && !s.available)return @"控制器未提供匹配的区域，灯效已停用。";
    if(!s.available)return @"正在读取灯光区域。";
    if(s.dark)return @"熄屏中，灯效暂停。";
    return @"已连接。选好区域和效果后，点「应用灯效」。";
}
static NSString *hesRgbDetail(BOOL readOK,HesRgbInfo s){
    if(!readOK)return @"请稍后再次打开窗口。";
    NSString *power=s.power>0?@"供电引脚已确认":s.power<0?@"供电未确认":@"供电待检查";
    if(s.online && s.registry && !s.found){
        return [NSString stringWithFormat:@"%@  ·  目录 %u  ·  灯效读取 %u  ·  空列表 %u  ·  查询错误 %u",
                power,s.registryReads,s.configReads,s.emptyLookups,s.lookupErrors];
    }
    if(!s.online || !s.found){
        return [NSString stringWithFormat:@"%@  ·  RPC %d / %d  ·  TFTP %d  ·  查询 %u / %u  ·  回复 %u / %u",
                power,s.rpcStage,s.rpcResult,s.tftpStage,s.registryRequests,s.lookups,s.responses,s.malformed];
    }
    if(s.serviceError || s.asynchronousError){
        uint32_t code=s.asynchronousError?:s.serviceError;
        return [NSString stringWithFormat:@"%@  ·  灯光服务返回错误 %u",power,code];
    }
    if(s.transportError)return [NSString stringWithFormat:@"%@  ·  通信错误 %u / %u",
                                 power,s.transportError>>16,s.transportError&65535u];
    return [NSString stringWithFormat:@"%@  ·  通信应答 %u  ·  服务应答 %u  ·  错误 %u",
            power,s.acknowledged,s.serviceAcks,s.errors];
}
static NSString *hesRgbReceipt(HesRgbInfo s,unsigned initial,unsigned serviceStart){
    const unsigned n=s.acknowledged-initial;
    if(s.asynchronousError || s.serviceError || s.transportError)return @"灯光请求出错，请查看下方状态。";
    if(n && n==s.serviceAcks-serviceStart)return @"灯光服务已接收请求，亮灭请以机身为准。";
    return @"收到通信应答，灯光执行结果尚未确认。";
}
