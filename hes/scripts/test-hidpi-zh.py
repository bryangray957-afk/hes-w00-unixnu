"""No host mode changes: enumerate read-only, simulate guest-only branches."""
from pathlib import Path
import runpy, subprocess
from hes_large_seed import settings, AGENT, PREF, SYSTEM_PREF

values = settings({'tilesize':64}, native=True, chinese=True, hidpi=True)
for p in (SYSTEM_PREF, PREF/'.GlobalPreferences.plist'):
    assert values[p]['AppleLanguages']==['zh-Hans','en']
args = values[AGENT]['ProgramArguments']
subprocess.run(['/bin/sh','-n','-c',args[2]],check=True)
assert 'guest > "$HOME/HES-Display.txt"' in args[2]
js = args[-1]
assert js == Path('hes/scripts/hidpi.js').read_text()
def execute(code, *argv):
    return subprocess.check_output(['osascript','-l','JavaScript','-e',code,*argv],text=True)
assert ' px / ' in execute(js,'read')
simulation = """
function run(){
    const dummy = function(s){return {dataUsingEncoding:()=>s}}
    let calls, state, report, modes, mismatch, error, attached, count
    function mode(w,scale=2,hz=60,usable=true) {
        const h=w*8/5
        return {w,h,pw:w*scale,ph:h*scale,hz,usable}
    }
    const cur = mode(1440,1)
    Object.assign(dummy,{
        CGMainDisplayID:()=>1,CGDisplayCopyDisplayMode:()=>state,
        CGDisplayModeGetWidth:m=>String(m.w), CGDisplayModeGetHeight:m=>String(m.h),
        CGDisplayModeGetPixelWidth:m=>String(m.pw), CGDisplayModeGetPixelHeight:m=>String(m.ph),
        CGDisplayModeGetRefreshRate:m=>m.hz, CGDisplayModeIsUsableForDesktopGUI:m=>m.usable,
        NSHomeDirectory:()=>"/Users/hes", CGDisplayIsBuiltin:()=>attached,
        CGDisplayCopyAllDisplayModes:()=>modes,CFArrayGetCount:a=>a.length,
        CFArrayGetValueAtIndex:(a,i)=>a[i],
        CGDisplaySetDisplayMode:(id,m)=>{calls++;if(error)return 1;state=m;return 0},
        NSScreen:{get screens(){return {count:String(count)}},get mainScreen(){
            return {frame:{size:{width:state.w,height:state.h}},backingScaleFactor:mismatch?1:2}
        }},
        NSFileHandle:{fileHandleWithStandardOutput:{writeData:s=>{report=s}}},
        NSRunLoop:{currentRunLoop:{runUntilDate:()=>{}}},NSDate:{dateWithTimeIntervalSinceNow:()=>0}
    })
    function check(list,w,n,opts={}) {
        state=opts.initial||cur; calls=0; report=""; modes=list; mismatch=opts.mismatch; error=opts.error
        attached=!opts.external; count=opts.count||1
        guest(["guest"])
        if (state.w!==w || calls!==n || !report.includes("启动时")) throw Error([state.w,w,calls,n])
    }
    const good=[mode(720),mode(640),mode(600),mode(480)]
    check(good,600,1)
    check([mode(640),mode(720),mode(800)],640,1)
    check([mode(720,1),mode(720)],720,1)
    check([mode(720,1),mode(480),mode(640,2,90),mode(600,2,60,false)],1440,0)
    check(good,600,0,{initial:mode(600)})
    check(good,1440,2,{mismatch:true})
    check(good,1440,1,{error:true})
    check(good,1440,0,{count:2})
    check(good,1440,0,{external:true})
    if (rank({w:2304,h:1440,hz:60},{w:1024,h:640,pw:2048,ph:1280,hz:60,usable:true})!==2) throw Error("rotation")
    return "OK"
}
"""
# Isolate all CoreGraphics, AppKit and dialog calls from the host.
mock = js.replace('function run(args)', 'function guest(args)').replace('ObjC.import("AppKit")','').replace('ObjC.import("CoreGraphics")','')
mock = mock.replace('$.','dummy.').replace('$(options)','dummy(options)').replace('$(report)','dummy(report)').replace('ObjC.unwrap','identity').replace('ObjC.castRefToObject','identity').replace('Application.currentApplication()', '({displayDialog:()=>{}})')
assert '$' not in mock and 'ObjC.' not in mock
assert execute(simulation.replace('    const cur = mode(1440,1)', '    const identity=x=>x;\n'+mock+'\n    const cur = mode(1440,1)')).strip()=='OK'
base = Path('upstream/drivers/GopFramebuffer/NativeLegacyDisplay.cpp').read_text()
inject = runpy.run_path('hes/display/hidpi.py')['inject']
new = inject(base)
assert 'FullFrameRequired' in new and '"RGBLayer_MaxScale",4' not in new
try:
    inject(new)
except AssertionError:
    pass
else:
    raise AssertionError('duplicate injection')
print('HES display injection, language, host readback and 10 simulated mode checks passed')
