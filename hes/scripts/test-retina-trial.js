// Exercise only mocked guest APIs. No access to the real display.
const assert=require('node:assert/strict'),fs=require('node:fs'),vm=require('node:vm')
const tablet=process.argv[2]==='tablet'
const js=fs.readFileSync(tablet?0:__dirname+'/retina-trial.js','utf8')
function check(action,opts={}) {
    const original=[1440,2304,1440,2304,60], target=[720,1152,1440,2304,60]
    original[4]=opts.hz||60
    target[4]=opts.targetHz||original[4]
    const modes=[original,[720,1152,720,1152,60],[640,1024,1280,2048,60],[720,1152,1440,2304,original[4]===120?60:120]]
    if(!opts.absent)modes.push(target)
    let cur=original, now=1000, output='', writes=[]
    function $(s){return {dataUsingEncoding:()=>s}}
    Object.assign($,{
        CGMainDisplayID:()=>1,CGDisplayCopyDisplayMode:()=>cur,
        CGDisplayModeGetWidth:m=>String(m[0]),CGDisplayModeGetHeight:m=>String(m[1]),
        CGDisplayModeGetPixelWidth:m=>String(m[2]),CGDisplayModeGetPixelHeight:m=>String(m[3]),
        CGDisplayModeGetRefreshRate:m=>m[4],CGDisplayModeIsUsableForDesktopGUI:()=>!opts.unusable,
        CGDisplayCopyAllDisplayModes:()=>modes,CFArrayGetCount:a=>String(a.length),
        CFArrayGetValueAtIndex:(a,i)=>a[i], NSHomeDirectory:()=>opts.host?'/Users/test':'/Users/hes',
        CGDisplayIsBuiltin:()=>1,CGDisplayVendorNumber:()=>0x610,CGDisplayModelNumber:()=>opts.other?1:0x756e6b6e,
        NSScreen:{screens:{count:opts.dual?'2':'1'},mainScreen:{backingScaleFactor:opts.bad?1:2,frame:{size:{width:720,height:1152}}}},
        NSRunLoop:{currentRunLoop:{runUntilDate:()=>{now+=2000}}},NSDate:{dateWithTimeIntervalSinceNow:()=>0},
        CGDisplaySetDisplayMode:(id,m)=>{writes.push(m);if(opts.error)return 1;cur=m;return 0},
        NSThread:{sleepForTimeInterval:()=>{now+=200}},
        NSFileManager:{defaultManager:{fileExistsAtPath:path=>path.endsWith('/done')?opts.done:opts.keep}},
        NSFileHandle:{fileHandleWithStandardOutput:{writeData:s=>{output+=s}}}
    })
    const ctx={$,Date:{now:()=>now},ObjC:{import:()=>{},unwrap:m=>m,castRefToObject:m=>m},
        Application:{currentApplication:()=>({displayDialog:(s,params)=>{
            if(tablet && action==="try")assert.ok(s.includes("系统报告 "+target[4]+" Hz"))
            return {gaveUp:!!opts.timeout,buttonReturned:params.buttons[opts.no?0:1]}
        }})}}
    const code=vm.runInNewContext(js+'\nrun',ctx)([action,'/tmp/mock',opts.late?2000:31000])
    if(action==='guard')assert.equal(output,'31000\n')
    if(writes.length)assert.deepEqual(writes,[action==='guard'?original:target])
    return [code,writes.length]
}
for(const key of ['absent','unusable','host','other','dual','late'])assert.deepEqual(check('try',{[key]:true}),['skip',0])
for(const [action,opts,result,n] of [
    ...(tablet ? [['eligible',{},'yes',0],['try',{hz:120},'keep',1],['try',{targetHz:90},'skip',0],
       ['try',{hz:90},'skip',0],['guard',{hz:120},'restored',1]] :
       [['ask',{},'yes',0],['ask',{no:true},'skip',0],['ask',{timeout:true},'skip',0]]),
    ['try',{},'keep',1],['try',{timeout:true},'undo',1],['try',{no:true},'undo',1],
    ['try',{bad:true},'invalid',1],['try',{error:true},'failed',1],['guard',{},'restored',1],
    ['guard',{done:true},'restored',1],['guard',{done:true,keep:true},'kept',0],
    ['guard',{error:true},'restore unconfirmed',1]])assert.deepEqual(check(action,opts),[result,n])
console.log(tablet?'20 tablet mode tests passed':'18 simulated native 2x guest selection and recovery checks passed')
