// SPDX-License-Identifier: BSD-2-Clause-Patent
// Launch the same single-file client for each operation. The main thread
// never opens USB, waits for an endpoint, or runs a command interpreter.
#import <AppKit/AppKit.h>
#include <inttypes.h>
#include <mach-o/dyld.h>
#include <unistd.h>
#ifdef HES_USB_GUEST
#import <IOKit/IOKitLib.h>
#import "hes-connector-labels.h"
#endif
static NSTextField *label(NSView *parent,NSString *value,int y,int size,BOOL bold){
    NSTextField *field=[NSTextField labelWithString:value];
    field.frame=NSMakeRect(26,y,474,size+11);
    field.font=[NSFont systemFontOfSize:size weight:bold?NSFontWeightSemibold:NSFontWeightRegular];
    field.lineBreakMode=NSLineBreakByTruncatingMiddle;
    [parent addSubview:field];
    return field;
}
static NSString *bytes(uint64_t n){
    return [NSByteCountFormatter stringFromByteCount:(long long)n countStyle:NSByteCountFormatterCountStyleFile];
}
@interface HesTransfer : NSObject <NSApplicationDelegate,NSWindowDelegate>
@end
@implementation HesTransfer {
    NSWindow *window;
    NSTextField *name,*status;
    NSProgressIndicator *bar;
    NSButton *send,*receive,*cancel;
    NSTask *client;
    BOOL stopping;
#ifdef HES_USB_GUEST
    NSTextField *cable,*ports,*screen;
    NSData *last,*lastClocks;
#endif
}
#ifdef HES_USB_GUEST
- (void)readPort:(NSTimer *)timer {
    if(timer && !window.visible)return;
    io_service_t s=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("HesBacklight"));
    NSData *sample=nil,*clocks=nil;
    HesConnectorInfo info={0};
    if(s){
        sample=CFBridgingRelease(IORegistryEntryCreateCFProperty(s,CFSTR(HES_CONNECTOR_PROPERTY),kCFAllocatorDefault,0));
        if(hesConnectorRead(sample,&info)){
            if((info.result&0xffff00ffu)==0xd9010002u)
                clocks=CFBridgingRelease(IORegistryEntryCreateCFProperty(s,CFSTR("HESUSBClocks"),kCFAllocatorDefault,0));
            else if((info.result>>16)==0xe60a || info.result==0xe60f0002)
                clocks=CFBridgingRelease(IORegistryEntryCreateCFProperty(s,CFSTR(HES_USB_STOP_PROPERTY),kCFAllocatorDefault,0));
        }
        IOObjectRelease(s);
    }
    if(!hesConnectorRead(sample,&info)){
        cable.stringValue=@"暂未收到 USB-C 状态";
        ports.stringValue=@"可继续使用下方的文件传输功能。";
        screen.stringValue=@"";
        last=nil;lastClocks=nil;
        return;
    }
    if([sample isEqualToData:last] && (lastClocks==clocks || [clocks isEqual:lastClocks]))return;
    last=sample;lastClocks=clocks;
    cable.stringValue=hesConnectorCable(info);
    ports.stringValue=hesConnectorDevices(info);
    screen.stringValue=hesConnectorStop(info,clocks) ?: hesConnectorClocks(info,clocks) ?: hesConnectorDisplay(info);
}
#endif
- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,526,279)
        styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable
        backing:NSBackingStoreBuffered defer:NO];
    window.releasedWhenClosed=NO;
    window.title=@"USB 文件传输";
    window.delegate=self;
    NSView *v=window.contentView;
#ifdef HES_USB_GUEST
    [window setContentSize:NSMakeSize(526,386)];
    window.title=@"USB-C 连接与文件传输";
    cable=label(v,@"",335,17,YES);
    ports=label(v,@"",310,13,NO);
    ports.textColor=NSColor.secondaryLabelColor;
    screen=label(v,@"",285,13,NO);
    NSBox *line=[[NSBox alloc] initWithFrame:NSMakeRect(26,270,474,1)];
    line.boxType=NSBoxSeparator;
    [v addSubview:line];
    [self readPort:nil];
    NSTimer *watch=[NSTimer scheduledTimerWithTimeInterval:1.0 target:self selector:@selector(readPort:) userInfo:nil repeats:YES];
    watch.tolerance=0.18;
    label(v,@"与 Mac 传输文件",222,21,YES);
    NSString *tip=@"平板使用临时存储，重启前请将需要的文件传回 Mac。";
#else
    label(v,@"与 HES 平板传输文件",222,21,YES);
    NSString *tip=@"接好数据线，在另一端选择相反的操作。接收时请选新文件名。";
#endif
    label(v,tip,193,13,NO).textColor=NSColor.secondaryLabelColor;
    name=label(v,@"选择要发送的文件，或指定本机接收位置。",149,14,YES);
    bar=[[NSProgressIndicator alloc] initWithFrame:NSMakeRect(26,123,474,15)];
    bar.indeterminate=NO;
    bar.maxValue=1;
    [v addSubview:bar];
    status=label(v,@"准备就绪",86,13,NO);
    status.textColor=NSColor.secondaryLabelColor;
    send=[NSButton buttonWithTitle:@"发送文件…" target:self action:@selector(choose:)];
    receive=[NSButton buttonWithTitle:@"接收文件…" target:self action:@selector(choose:)];
    cancel=[NSButton buttonWithTitle:@"取消传输" target:self action:@selector(stop:)];
    send.frame=NSMakeRect(237,26,132,36);
    receive.frame=NSMakeRect(372,26,132,36);
    cancel.frame=NSMakeRect(21,26,115,36);
    cancel.enabled=NO;
    [v addSubview:send];[v addSubview:receive];[v addSubview:cancel];
    [window center];[window makeKeyAndOrderFront:nil];[NSApp activate];
}
- (void)choose:(id)sender {
    if(client)return;
    BOOL outbound=sender==send;
    NSSavePanel *panel;
    NSPopUpButton *format=nil;
    if(outbound){
        NSOpenPanel *picker=[NSOpenPanel openPanel];
        picker.allowsMultipleSelection=NO;picker.canChooseDirectories=NO;
        picker.resolvesAliases=NO;picker.prompt=@"发送";
        panel=picker;
    }else{
        panel=[NSSavePanel savePanel];
        NSDateFormatter *clock=[NSDateFormatter new];
        clock.locale=[NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
        clock.dateFormat=@"yyyyMMdd-HHmmss";
        panel.prompt=@"接收";
        panel.nameFieldStringValue=[@"接收-" stringByAppendingString:[clock stringFromDate:NSDate.date]];
        panel.message=@"可直接接收，或点选文件类型。已有扩展名会保留，不会覆盖文件。";
        format=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(0,0,282,32) pullsDown:NO];
        [format addItemsWithTitles:@[@"自动识别常用视频、图片和 PDF",@"MP4 视频",@"MOV 视频",
                                     @"JPG 图片",@"PNG 图片",@"PDF 文档",@"ZIP 压缩包",@"不添加扩展名"]];
        panel.accessoryView=format;
        panel.extensionHidden=NO;
        panel.canSelectHiddenExtension=NO;
    }
    [panel beginSheetModalForWindow:window completionHandler:^(NSModalResponse result){
        if(result!=NSModalResponseOK || !panel.URL.isFileURL || self->client)return;
        NSURL *target=panel.URL;
        const NSInteger choice=format.indexOfSelectedItem;
        NSArray<NSString *> *suffix=@[@"",@"mp4",@"mov",@"jpg",@"png",@"pdf",@"zip",@""];
        if(!outbound && choice>0 && choice<(NSInteger)suffix.count && suffix[choice].length &&
           ![target.lastPathComponent containsString:@"."]){
            target=[target URLByAppendingPathExtension:suffix[choice]];
        }
        if(target.isFileURL)[self start:target sending:outbound infer:!outbound && choice==0];
    }];
}
- (void)start:(NSURL *)file sending:(BOOL)outbound infer:(BOOL)infer {
    status.textColor=NSColor.secondaryLabelColor;
    bar.doubleValue=0;
    name.stringValue=file.lastPathComponent;
    if(!outbound && [NSFileManager.defaultManager fileExistsAtPath:file.path]){
        status.stringValue=@"该文件已存在，请选择新文件名。";return;
    }
    char path[PATH_MAX];uint32_t n=sizeof path;
    if(_NSGetExecutablePath(path,&n)){status.stringValue=@"无法定位传输工具。";return;}
    NSTask *task=[NSTask new];
    task.executableURL=[NSURL fileURLWithFileSystemRepresentation:path isDirectory:NO relativeToURL:nil];
    task.arguments=@[outbound?@"send":@"receive",file.path];
    task.environment=@{@"HES_USB_PROGRESS":@"1",@"HES_USB_AUTOTYPE":infer?@"1":@"0",@"PATH":@"/usr/bin:/bin",@"LANG":@"C"};
    NSPipe *pipe=[NSPipe pipe];
    task.standardOutput=pipe;
    task.standardInput=NSFileHandle.fileHandleWithNullDevice;
    int fd=dup(pipe.fileHandleForReading.fileDescriptor);
    FILE *input=fd>=0?fdopen(fd,"r"):NULL;
    if(!input || ![task launchAndReturnError:NULL]){
        if(input)fclose(input);else if(fd>=0)close(fd);
        status.stringValue=@"无法启动传输工具。";return;
    }
    client=task;stopping=NO;
    send.enabled=receive.enabled=NO;cancel.enabled=YES;
    bar.indeterminate=YES;[bar startAnimation:nil];
    status.stringValue=outbound?@"请在另一端选择接收文件…":@"请在另一端选择发送文件…";
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{
        char row[96];uint64_t total,done;
        while(fgets(row,sizeof row,input)){
            if(infer && !strncmp(row,"HES_TYPE ",9)){
                NSString *type=[[NSString stringWithUTF8String:row+9]
                    stringByTrimmingCharactersInSet:NSCharacterSet.newlineCharacterSet];
                if(type && [@[@"mp4",@"mov",@"jpg",@"png",@"pdf"] containsObject:type])
                    dispatch_async(dispatch_get_main_queue(),^{
                        if(self->client==task)self->name.stringValue=[file.lastPathComponent stringByAppendingPathExtension:type];
                    });
                continue;
            }
            if(sscanf(row,"HES %" SCNu64 " %" SCNu64,&total,&done)!=2 || total>INT64_MAX || done>total)continue;
            dispatch_async(dispatch_get_main_queue(),^{
                if(self->client!=task || self->stopping)return;
                [self->bar stopAnimation:nil];self->bar.indeterminate=NO;
                self->bar.doubleValue=total?(double)done/(double)total:0;
                self->status.stringValue=done==total?@"正在确认文件完整性…":
                    [NSString stringWithFormat:@"%@  /  %@",bytes(done),bytes(total)];
            });
        }
        fclose(input);
        [task waitUntilExit];
        dispatch_async(dispatch_get_main_queue(),^{
            if(self->client!=task)return;
            [self->bar stopAnimation:nil];self->bar.indeterminate=NO;
            if(task.terminationReason==NSTaskTerminationReasonExit && !task.terminationStatus){
                self->status.textColor=NSColor.systemGreenColor;
                self->status.stringValue=@"传输完成，已验证配对和文件校验码。";
                self->bar.doubleValue=1;
            }else{
                self->status.stringValue=self->stopping?@"已取消，请检查接收位置。":
                    @"传输未确认。请检查设备配对、数据线和剩余空间。";
                self->bar.doubleValue=0;
            }
            self->send.enabled=self->receive.enabled=YES;self->cancel.enabled=NO;
            self->client=nil;
        });
    });
}
- (void)stop:(id)sender {
    if(!client || stopping)return;
    stopping=YES;cancel.enabled=NO;
    status.stringValue=@"正在结束本次传输…";
    if(client.running)[client terminate];
}
- (BOOL)windowShouldClose:(NSWindow *)sender {
    if(client)[self stop:nil];
    return !client;
}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender {
    if(client)[self stop:nil];
    return client?NSTerminateCancel:NSTerminateNow;
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app{return YES;}
@end
int hes_usb_window(void){
    @autoreleasepool{
        [NSApplication sharedApplication];
        __attribute__((objc_precise_lifetime)) HesTransfer *controller=[HesTransfer new];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        NSApp.delegate=controller;
        [NSApp run];
    }
    return 0;
}
