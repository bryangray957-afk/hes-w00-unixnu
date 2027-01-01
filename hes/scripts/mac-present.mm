// Brief, non-activating Metal timing probe. No screen capture. Build with
// xcrun clang++ -std=c++17 -fobjc-arc -framework Cocoa -framework QuartzCore -framework Metal
#import <Cocoa/Cocoa.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <QuartzCore/CAMetalDisplayLink.h>
#include <atomic>
#include <algorithm>
#include <vector>

static constexpr int frames=192, warm=12;
struct Stamp {
    double update,target,commit,start,end,complete,present;
    std::atomic<bool> done{false},shown{false};
};
static Stamp times[frames];
static std::atomic<int> sent,completed,presented,failed;
static int outstanding,overlap;
static id<MTLCommandQueue> queue;
static id<MTLTexture> work[3];

@interface Probe : NSObject<CAMetalDisplayLinkDelegate>
@end
@implementation Probe
- (void)metalDisplayLink:(CAMetalDisplayLink *)link needsUpdate:(CAMetalDisplayLinkUpdate *)u {
    @autoreleasepool {
        const int i=sent.load();
        if(i>=frames || failed)return;
        if(i>=3 && !times[i-3].done)return; // never overwrite an in-use slot
        auto &t=times[i];
        t.update=CACurrentMediaTime();
        t.target=u.targetPresentationTimestamp;
        auto d=u.drawable;
        auto cb=[queue commandBuffer];
        if(!cb || !d){failed++;return;}
        for(int pass=0;pass<2;++pass){
            auto r=[MTLRenderPassDescriptor renderPassDescriptor];
            auto c=r.colorAttachments[0];
            c.texture=pass?d.texture:work[i%3];
            c.loadAction=MTLLoadActionClear;
            c.storeAction=MTLStoreActionStore;
            c.clearColor=MTLClearColorMake(.08,.16+.0001*(i%64),.24,1);
            auto enc=[cb renderCommandEncoderWithDescriptor:r];
            if(!enc){failed++;return;}
            [enc endEncoding];
        }
        [d addPresentedHandler:^(id<MTLDrawable> x){
            times[i].present=x.presentedTime;
            times[i].shown=true;
            presented++;
        }];
        [cb addCompletedHandler:^(id<MTLCommandBuffer> x){
            if(x.status!=MTLCommandBufferStatusCompleted)failed++;
            times[i].start=x.GPUStartTime;
            times[i].end=x.GPUEndTime;
            times[i].complete=CACurrentMediaTime();
            times[i].done=true;
            completed++;
        }];
        [cb presentDrawable:d];
        t.commit=CACurrentMediaTime();
        if(i>=warm && !times[i-1].shown)++overlap;
        sent++;
        outstanding=std::max(outstanding,i+1-int(completed.load()));
        [cb commit];
    }
}
@end

int main(int argc,const char *argv[]) { @autoreleasepool {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    auto display=NSScreen.mainScreen;
    auto gpu=MTLCreateSystemDefaultDevice();
    if(!display || !gpu)return 2;
    queue=[gpu newCommandQueue];
    auto spec=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float
        width:1440 height:2304 mipmapped:NO];
    spec.usage=MTLTextureUsageRenderTarget;
    spec.storageMode=MTLStorageModePrivate;
    for(auto &t:work){t=[gpu newTextureWithDescriptor:spec]; if(!t)return 3;}
    NSRect area=display.visibleFrame;
    auto w=[[NSPanel alloc] initWithContentRect:NSMakeRect(NSMaxX(area)-29,NSMinY(area)+1,28,14)
        styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel
        backing:NSBackingStoreBuffered defer:NO];
    w.ignoresMouseEvents=YES; w.hasShadow=NO; w.hidesOnDeactivate=NO;
    w.level=NSFloatingWindowLevel;
    auto l=[CAMetalLayer layer];
    l.device=gpu;
    l.pixelFormat=MTLPixelFormatBGRA8Unorm;
    l.drawableSize=CGSizeMake(56,28);
    w.contentView.wantsLayer=YES;
    w.contentView.layer=l;
    [w orderFrontRegardless];
    auto link=[[CAMetalDisplayLink alloc] initWithMetalLayer:l];
    if(argc==2 && !strcmp(argv[1],"--latency-one"))link.preferredFrameLatency=1;
    __attribute__((objc_precise_lifetime)) Probe *probe=[Probe new];
    link.delegate=probe;
    printf("device=%s hz=%ld layerPool=%lu displaySync=%d latency=%.2f\n",gpu.name.UTF8String,
        long(display.maximumFramesPerSecond),(unsigned long)l.maximumDrawableCount,l.displaySyncEnabled,
        link.preferredFrameLatency);
    [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSDefaultRunLoopMode];
    const double deadline=CACurrentMediaTime()+6;
    while((presented<frames || completed<frames) && !failed && CACurrentMediaTime()<deadline)
        @autoreleasepool { [NSRunLoop.mainRunLoop runMode:NSDefaultRunLoopMode
            beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.02]]; }
    [link invalidate];
    [w orderOut:nil];
    printf("issued=%d done=%d presented=%d failed=%d peakGpuPending=%d commitBeforePriorPresentationCallback=%d/%d\n",
        int(sent),int(completed),int(presented),int(failed),outstanding,overlap,frames-warm);
    if(failed || completed!=frames || presented!=frames)return 4;
    std::vector<double> dt,prep,wait,gpuTime,lead,finish,err;
    int longGap=0,queued=0,peak=0;
    for(int i=warm;i<frames;++i){
        const auto &t=times[i];
        if(!t.done || !t.shown || t.present<=0 || t.start<=0 || t.end<t.start)return 5;
        dt.push_back(t.present-times[i-1].present);
        if(dt.back()>=.020)longGap++;
        if(t.commit<times[i-1].present)queued++;
        int prior=0;
        for(int j=i-1;j>=0 && times[j].present>t.commit;--j)++prior;
        peak=std::max(peak,prior+1);
        prep.push_back(t.commit-t.update);
        wait.push_back(t.start-t.commit);
        gpuTime.push_back(t.end-t.start);
        finish.push_back(t.complete-t.end);
        lead.push_back(t.present-t.commit);
        err.push_back(t.present-t.target);
    }
    auto report=[](const char *name,auto &v){
        std::sort(v.begin(),v.end());
        printf("%s_ms p50=%.3f p95=%.3f max=%.3f\n",name,1000*v[v.size()/2],
            1000*v[(v.size()*95-1)/100],1000*v.back());
    };
    printf("presentedHz=%.2f ge20ms=%d nextCommitBeforePriorPresent=%d/%d peakUnpresented=%d\n",
        (frames-warm)/(times[frames-1].present-times[warm-1].present),longGap,queued,frames-warm,peak);
    report("presentInterval",dt);report("updateToCommit",prep);report("commitToGPU",wait);
    report("GPU",gpuTime);report("gpuEndToCallback",finish);report("commitToPresent",lead);
    report("actualMinusTarget",err);
    return 0;
} }
