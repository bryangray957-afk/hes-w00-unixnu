// HES 1440 x 2304. CoreGraphics backing dimensions are distinct from panel pixels.
function rank(cur,m) {
    if (!m.usable || (cur.w < cur.h) !== (m.w < m.h) ||
        m.pw !== m.w*2 || m.ph !== m.h*2 || m.hz !== cur.hz) return 0
    const w = Math.min(m.w,m.h), h = Math.max(m.w,m.h)
    if (w*8 !== h*5) return 0
    // Prefer the larger UI. Keep the 480 pt option manual to avoid clipped dialogs.
    return ({600:3,640:2,720:1})[w] || 0
}
function run(args) {
    ObjC.import("AppKit")
    ObjC.import("CoreGraphics")
    const id = $.CGMainDisplayID()
    function info(m) {
        return {w:Number($.CGDisplayModeGetWidth(m)),h:Number($.CGDisplayModeGetHeight(m)),
            pw:Number($.CGDisplayModeGetPixelWidth(m)),ph:Number($.CGDisplayModeGetPixelHeight(m)),
            hz:$.CGDisplayModeGetRefreshRate(m),usable:$.CGDisplayModeIsUsableForDesktopGUI(m)}
    }
    function describe(m) {
        return m.w+" × "+m.h+" pt / "+m.pw+" × "+m.ph+" px / "+m.hz+" Hz"
    }
    const original = $.CGDisplayCopyDisplayMode(id), cur = info(original)
    const guest = args[0] === "guest" && ObjC.unwrap($.NSHomeDirectory()) === "/Users/hes"
    const options = {}
    options[ObjC.unwrap(ObjC.castRefToObject($.kCGDisplayShowDuplicateLowResolutionModes))] = true
    const modes = $.CGDisplayCopyAllDisplayModes(id,$(options))
    const rows = [], choices = []
    let selected, best = rank(cur,cur)
    for (let i=0;i<$.CFArrayGetCount(modes);i++) {
        const ref = ObjC.castRefToObject($.CFArrayGetValueAtIndex(modes,i))
        const m = info(ref), score = rank(cur,m)
        rows.push(describe(m))
        if (m.usable && m.pw === m.w*2 && m.ph === m.h*2) {
            const label = m.w+"×"+m.h
            if (choices.indexOf(label)<0) choices.push(label)
        }
        if (score > best) { selected=ref; best=score }
    }
    if (!guest) return [describe(cur)].concat(rows).join("\n")
    let result = "保留当前模式"
    function settle() {
        $.NSRunLoop.currentRunLoop.runUntilDate($.NSDate.dateWithTimeIntervalSinceNow(3))
    }
    if (selected && Number($.NSScreen.screens.count) === 1 && $.CGDisplayIsBuiltin(id)) {
        const err = $.CGDisplaySetDisplayMode(id,selected,null)
        if (err) result = "切换失败 "+err
        else {
            let valid=false
            try {
                settle()
                const m = info($.CGDisplayCopyDisplayMode(id)), screen=$.NSScreen.mainScreen
                valid = rank(cur,m) === best && screen.frame.size.width === m.w &&
                    screen.frame.size.height === m.h && screen.backingScaleFactor === 2
            } finally {
                if (!valid) {
                    result = "复核未通过，恢复返回 "+$.CGDisplaySetDisplayMode(id,original,null)
                    settle()
                } else result = "已切换 HiDPI"
            }
        }
    }
    const text = describe(info($.CGDisplayCopyDisplayMode(id)))+"\n"+result+
        "\nHiDPI 可选尺寸 "+(choices.join("、") || "无")
    const report = [text,"启动时 "+describe(cur)].concat(rows).join("\n")
    $.NSFileHandle.fileHandleWithStandardOutput.writeData($(report).dataUsingEncoding($.NSUTF8StringEncoding))
    const app = Application.currentApplication()
    app.includeStandardAdditions = true
    try {
        app.displayDialog(text,{withTitle:"HES · 显示模式",buttons:["好"],defaultButton:1,givingUpAfter:90})
    } catch(e) {}

}
