// Query only. No mode change at login, even if a HiDPI mode is available.
function run(args) {
    ObjC.import("AppKit")
    ObjC.import("CoreGraphics")
    const id = $.CGMainDisplayID()
    const key = ObjC.unwrap(ObjC.castRefToObject($.kCGDisplayShowDuplicateLowResolutionModes))
    const opt = {}
    opt[key] = true
    const modes = $.CGDisplayCopyAllDisplayModes(id,$(opt))
    const rows = [], retina = [], other = []
    function info(m) {
        const w=Number($.CGDisplayModeGetWidth(m)), h=Number($.CGDisplayModeGetHeight(m))
        const pw=Number($.CGDisplayModeGetPixelWidth(m)), ph=Number($.CGDisplayModeGetPixelHeight(m))
        const usable=$.CGDisplayModeIsUsableForDesktopGUI(m)
        return {name:w+"×"+h, two:pw===2*w && ph===2*h, usable:usable,
                text:w+"×"+h+" pt / "+pw+"×"+ph+" px / "+$.CGDisplayModeGetRefreshRate(m)+" Hz"}
    }
    for (let i=0;i<$.CFArrayGetCount(modes);i++) {
        const m=info(ObjC.castRefToObject($.CFArrayGetValueAtIndex(modes,i)))
        rows.push(m.text+(m.usable?"":" [非桌面]"))
        const list=m.usable ? retina : other
        if (m.two && list.indexOf(m.name)<0) list.push(m.name)
    }
    const identity=$.CGDisplayVendorNumber(id).toString(16)+" / "+$.CGDisplayModelNumber(id).toString(16)
    const screen=$.NSScreen.mainScreen
    const text=info($.CGDisplayCopyDisplayMode(id)).text+"\n显示器编号 "+identity+
        "，AppKit "+screen.backingScaleFactor+"×\nHiDPI "+(retina.join("、")||"无")+
        "\n非桌面 2× "+(other.join("、")||"无")
    const report=[text].concat(rows).join("\n")
    if (args[0]!=="guest" || ObjC.unwrap($.NSHomeDirectory())!=="/Users/hes") return report
    $.NSFileHandle.fileHandleWithStandardOutput.writeData($(report).dataUsingEncoding($.NSUTF8StringEncoding))
    const app=Application.currentApplication()
    app.includeStandardAdditions=true
    app.displayDialog(text,{withTitle:"显示检测 · 未切换分辨率",buttons:["好"],defaultButton:1,givingUpAfter:120})
}
