"""Check selection with synthetic modes and read the host display without changing it."""
from hes_large_seed import settings, AGENT, PREF
import subprocess, re

prefs = settings({'tilesize':64}, native=True)
assert prefs[PREF/'com.apple.universalaccess.plist']['AppleMenuBarFontSize'] == 16
program = prefs[AGENT]['ProgramArguments']
assert program[2].endswith(' -e "$1" guest')
subprocess.run(['/bin/sh','-n','-c',program[2]],check=True)
js = program[-1]
test = """
function run() {
    const current = {pw:2304, ph:1440, w:1152, h:720, hz:60, usable:true}
    const m = Object.assign({},current,{w:768,h:480})
    const test = [score(current,m),score(current,current)]
    for (const extra of [{w:960,h:600},{w:960},{pw:1920,ph:1200},{usable:false},{hz:30},{w:576,h:360}])
        test.push(score(current,Object.assign({},m,extra)))
    test.push(score({pw:1440,ph:2304,hz:60,w:720,h:1152},{pw:1440,ph:2304,hz:60,w:480,h:768,usable:true}))
    return test.join(',')
}
"""
def execute(code,*args):
    return subprocess.check_output(['/usr/bin/osascript','-l','JavaScript','-e',code,*args],text=True).strip()
assert execute(js.split('function run(')[0]+test)=='3,0,2,0,0,0,0,0,3'
result=execute(js,'read')
assert re.match(r'\d+ × \d+ pt\n[\d.]+× AppKit\n.* px / .* Hz\n.* px / .* Hz',result)
print('Mode scoring, native dimensions, guest argument and read-only enumeration passed')
