// The shell can launch this helper. Only a visible confirmation here may
// select Fastboot. Kernel state expires and cannot initiate a restart.
#import <AppKit/AppKit.h>
#include <sys/sysctl.h>
#include <unistd.h>
#include <string.h>
#include <stdio.h>

static int destination(int value){
    if(sysctlbyname("kern.hes_menu_destination",NULL,NULL,&value,sizeof value)){
        perror("无法设置重启目标");
        return 1;
    }
    return 0;
}
int main(int argc,const char **argv){
    if(getuid()!=501 || geteuid()!=501)return 1;
    if(argc==2 && !strcmp(argv[1],"--cancel"))return destination(0);
    if(argc!=1)return 1;
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        NSAlert *alert=[NSAlert new];
        alert.alertStyle=NSAlertStyleWarning;
        alert.messageText=@"重启到 Fastboot";
        alert.informativeText=@"重启会清空临时 Data。请先将文件保存到外部设备。只进入 Fastboot，不刷写分区。";
        [alert addButtonWithTitle:@"取消"];
        [alert addButtonWithTitle:@"重启到 Fastboot"];
        [NSApp activate];
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,30*NSEC_PER_SEC),dispatch_get_main_queue(),^{
            if(NSApp.modalWindow==alert.window)[NSApp abortModal];
        });
        if([alert runModal]!=NSAlertSecondButtonReturn)return 2;
        return destination(1);
    }
}
