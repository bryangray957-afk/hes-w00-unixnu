// Guest login only. Pass "read" for a non-interactive host test.
function run(args) {
    ObjC.import("AppKit")
    ObjC.import("CoreGraphics")
    const screen = $.NSScreen.mainScreen
    const size = screen.frame.size
    const mode = $.CGDisplayCopyDisplayMode($.CGMainDisplayID())
    const text = size.width + " × " + size.height + " pt\n" +
        screen.backingScaleFactor + "× AppKit\n" +
        $.CGDisplayModeGetPixelWidth(mode) + " × " + $.CGDisplayModeGetPixelHeight(mode) + " px"
    if (args[0] === "read") return text
    const app = Application.currentApplication()
    app.includeStandardAdditions = true
    app.displayDialog(text, {withTitle:"HES · 显示尺寸", buttons:["好"], defaultButton:1, givingUpAfter:60})
}
