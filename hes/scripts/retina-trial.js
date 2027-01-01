// HES only, one eligible 2x geometry. The guard retains the original mode.
function run(args) {
    ObjC.import("AppKit")
    ObjC.import("CoreGraphics")
    const id=$.CGMainDisplayID(), action=args[0]
    const cur=()=>$.CGDisplayCopyDisplayMode(id)
    const original=cur()
    function matches(m,scale) {
        return Number($.CGDisplayModeGetWidth(m))*scale===1440 &&
            Number($.CGDisplayModeGetHeight(m))*scale===2304 &&
            Number($.CGDisplayModeGetPixelWidth(m))===1440 &&
            Number($.CGDisplayModeGetPixelHeight(m))===2304 &&
            Number($.CGDisplayModeGetRefreshRate(m))===60
    }
    const opt={}
    opt[ObjC.unwrap(ObjC.castRefToObject($.kCGDisplayShowDuplicateLowResolutionModes))]=true
    const modes=$.CGDisplayCopyAllDisplayModes(id,$(opt))
    let target
    for(let i=0;i<Number($.CFArrayGetCount(modes));i++){
        const m=ObjC.castRefToObject($.CFArrayGetValueAtIndex(modes,i))
        if(matches(m,2) && $.CGDisplayModeIsUsableForDesktopGUI(m)){target=m;break}
    }
    if(action==="read") return target?"720×1152":"unavailable"
    if(ObjC.unwrap($.NSHomeDirectory())!=="/Users/hes" ||
       Number($.NSScreen.screens.count)!==1 || !$.CGDisplayIsBuiltin(id) ||
       Number($.CGDisplayVendorNumber(id))!==0x610 || Number($.CGDisplayModelNumber(id))!==0x756e6b6e ||
       !matches(original,1) || !target) return "skip"
    function ask(text,yes,no,seconds) {
        const app=Application.currentApplication()
        app.includeStandardAdditions=true
        const r=app.displayDialog(text,{withTitle:"原生 2 倍显示",buttons:[no,yes],defaultButton:1,givingUpAfter:seconds})
        return !r.gaveUp && r.buttonReturned===yes
    }
    if(action==="ask") return ask("试用 720 × 1152 点，保持 1440 × 2304 像素。若黑屏请勿触摸，约 30 秒后会尝试恢复。","试用 2 倍","暂不切换",120)?"yes":"skip"
    const exists=name=>$.NSFileManager.defaultManager.fileExistsAtPath(args[1]+"/"+name)
    if(action==="guard"){
        const end=Date.now()+30000
        $.NSFileHandle.fileHandleWithStandardOutput.writeData($(String(end)+"\n").dataUsingEncoding($.NSUTF8StringEncoding))
        while(Date.now()<end && !exists("done")) $.NSThread.sleepForTimeInterval(0.2)
        if(exists("keep"))return "kept"
        const err=$.CGDisplaySetDisplayMode(id,original,null)
        $.NSThread.sleepForTimeInterval(1)
        return err===0 && matches(cur(),1)?"restored":"restore unconfirmed"
    }
    if(action!=="try" || !(Number(args[2])-Date.now()>21000))return "skip"
    if($.CGDisplaySetDisplayMode(id,target,null)!==0)return "failed"
    $.NSRunLoop.currentRunLoop.runUntilDate($.NSDate.dateWithTimeIntervalSinceNow(2))
    const s=$.NSScreen.mainScreen
    if(!matches(cur(),2) || Number(s.backingScaleFactor)!==2 ||
       Number(s.frame.size.width)!==720 || Number(s.frame.size.height)!==1152)return "invalid"
    if(ask("画面和触控正常吗？15 秒内未确认将尝试恢复原显示。","保留","恢复",15) &&
       Date.now()<Number(args[2])-1500 && matches(cur(),2))return "keep"
    return "undo"
}
