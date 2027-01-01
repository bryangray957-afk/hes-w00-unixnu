// Only select modes exposed by CoreGraphics with the exact native backing.
function score(current, m) {
    if (!m.usable || m.pw !== current.pw || m.ph !== current.ph ||
        !((m.pw === 2304 && m.ph === 1440) || (m.pw === 1440 && m.ph === 2304)) ||
        m.hz !== current.hz || m.w >= current.w || m.h >= current.h ||
        m.w * m.ph !== m.h * m.pw) return 0
    if (m.w * 3 === m.pw) return 3
    if (m.w * 12 === m.pw * 5) return 2
    return 0
}
function run(args) {
    ObjC.import("AppKit")
    ObjC.import("CoreGraphics")
    const id = $.CGMainDisplayID()
    function info(m) {
        return {w:Number($.CGDisplayModeGetWidth(m)), h:Number($.CGDisplayModeGetHeight(m)),
                pw:Number($.CGDisplayModeGetPixelWidth(m)), ph:Number($.CGDisplayModeGetPixelHeight(m)),
                hz:$.CGDisplayModeGetRefreshRate(m), usable:$.CGDisplayModeIsUsableForDesktopGUI(m)}
    }
    function describe(m) {
        return m.w+" × "+m.h+" pt / "+m.pw+" × "+m.ph+" px / "+m.hz+" Hz"
    }
    function snapshot() {
        const s = $.NSScreen.mainScreen
        const size = s.frame.size
        return size.width+" × "+size.height+" pt\n"+s.backingScaleFactor+"× AppKit\n"+describe(info($.CGDisplayCopyDisplayMode(id)))
    }
    const original = $.CGDisplayCopyDisplayMode(id)
    const cur = info(original)
    const before = snapshot()
    const modes = $.CGDisplayCopyAllDisplayModes(id,null)
    let best = 0, selected, rows = [], status = "保留原模式"
    for (let i=0; i<$.CFArrayGetCount(modes); i++) {
        const mode = ObjC.castRefToObject($.CFArrayGetValueAtIndex(modes,i))
        const m = info(mode)
        rows.push(describe(m)+(m.usable ? "" : " [非桌面]"))
        const rank = score(cur,m)
        if (rank > best) { best = rank; selected = mode }
    }
    if (args[0] === "read") return before+"\n"+rows.join("\n")
    if (args[0] !== "guest" || ObjC.unwrap($.NSHomeDirectory()) !== "/Users/hes") return before
    if (best && Number($.NSScreen.screens.count) === 1) {
        const err = $.CGDisplaySetDisplayMode(id,selected,null)
        status = "切换返回 "+err
        if (!err) {
            $.NSRunLoop.currentRunLoop.runUntilDate($.NSDate.dateWithTimeIntervalSinceNow(3))
            const after = info($.CGDisplayCopyDisplayMode(id))
            const size = $.NSScreen.mainScreen.frame.size
            if (score(cur,after) !== best || size.width !== after.w || size.height !== after.h) {
                status = "恢复原模式返回 "+$.CGDisplaySetDisplayMode(id,original,null)
                $.NSRunLoop.currentRunLoop.runUntilDate($.NSDate.dateWithTimeIntervalSinceNow(2))
            } else status = "已切换原生像素模式"
        }
    }
    const text = snapshot()+"\n"+status+"，共 "+rows.length+" 个模式"
    const report = text+"\n\n启动时\n"+before+"\n\n"+rows.join("\n")
    const saved = $(report).writeToFileAtomicallyEncodingError("/Users/hes/HES-Display.txt",true,$.NSUTF8StringEncoding,null)
    const app = Application.currentApplication()
    app.includeStandardAdditions = true
    app.displayDialog(text+(saved ? "\n已保存到 ~/HES-Display.txt" : ""), {withTitle:"HES · 显示尺寸", buttons:["好"], defaultButton:1, givingUpAfter:120})
}
