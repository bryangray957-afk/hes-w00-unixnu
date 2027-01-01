// Shared read-only status in the menu bar and tablet controls.
#pragma once
#import <IOKit/IOKitLib.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#import "HesPanel.h"

static NSDictionary *properties(const char *cls) {
    io_service_t s=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching(cls));
    if(!s)return @{};
    CFMutableDictionaryRef d=NULL;
    kern_return_t r=IORegistryEntryCreateCFProperties(s,&d,kCFAllocatorDefault,0);
    IOObjectRelease(s);
    return !r && d ? CFBridgingRelease(d) : @{};
}
static NSString *battery(NSDictionary *d){
    if(!d[@"CurrentCapacity"])return @"等待读数";
    NSString *status=@"正在放电";
    if([d[@"HESReadingStale"] boolValue])status=@"上次读数";
    else if([d[@"IsCharging"] boolValue])status=@"充电中";
    else if([d[@"ExternalConnected"] boolValue])
        status=[d[@"FullyCharged"] boolValue]?@"已充满":@"已接电，未充电";
    return [NSString stringWithFormat:@"%@%%  ·  %@",d[@"CurrentCapacity"],status];
}
static BOOL usableAddress(const struct sockaddr *sa){
    if(!sa)return NO;
    if(sa->sa_family==AF_INET){
        const uint32_t ip=ntohl(((const struct sockaddr_in *)sa)->sin_addr.s_addr);
        return (ip>>24)!=0 && (ip>>24)!=127 && (ip>>16)!=0xa9fe && (ip>>24)<224;
    }
    if(sa->sa_family==AF_INET6){
        const struct in6_addr *ip=&((const struct sockaddr_in6 *)sa)->sin6_addr;
        return !IN6_IS_ADDR_LINKLOCAL(ip) && !IN6_IS_ADDR_UNSPECIFIED(ip) &&
               !IN6_IS_ADDR_LOOPBACK(ip) && !IN6_IS_ADDR_MULTICAST(ip);
    }
    return NO;
}
static BOOL assigned(void){
    struct ifaddrs *all=NULL;
    if(getifaddrs(&all))return NO;
    BOOL found=NO;
    for(const struct ifaddrs *p=all;p;p=p->ifa_next){
        if((p->ifa_flags&IFF_UP) && p->ifa_name && !strcmp(p->ifa_name,"en0") &&
           usableAddress(p->ifa_addr)){found=YES;break;}
    }
    freeifaddrs(all);
    return found;
}
static NSString *wireless(int phase,unsigned flags,unsigned join,BOOL address){
    if(phase<0)return @"未能启动";
    if(phase<20)return phase?@"正在启动":@"等待设备";
    if(flags&4)return address?@"已连接，已获取 IP":@"已关联，等待 IP";
    if(join==HesJoinInvalid)return @"预存配置无效";
    if(join==HesJoinRejected)return @"认证失败，请检查网络设置";
    if(join==HesJoinTimeout)return @"自动连接超时";
    if(!(flags&1))return @"等待连接服务";
    if(join==HesJoinAuth)return @"正在自动连接";
    if(join==HesJoinSearch)return @"正在查找预存网络";
    return flags&2?@"已扫描，未连接":@"扫描中";
}
