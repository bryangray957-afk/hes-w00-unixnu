"""Build and sign the local macOS tablet controls in the private scratch tree."""
import os,subprocess,plistlib,json,re
from pathlib import Path
here=Path(__file__).resolve().parent
out=Path(os.environ['HES_DAILY_WORK']).resolve(strict=True)/'controls'
app=out/'平板控制.app'
exe=app/'Contents/MacOS/HesControls'
exe.parent.mkdir(parents=True,exist_ok=True)
def run(*cmd):
    return subprocess.run(cmd,check=True)
run('xcrun','--sdk','macosx','clang','-target','arm64-apple-macos27.0','-fobjc-arc','-Os',
    '-Wall','-Wextra','-Werror','-Wno-unused-parameter','-framework','Cocoa','-framework','CoreAudio',
    '-framework','IOKit',here/'HesControls.m','-o',exe)
(app/'Contents/Info.plist').write_bytes(plistlib.dumps(dict(
    CFBundleIdentifier='local.hes.controls',CFBundleExecutable=exe.name,CFBundleName='平板控制',
    CFBundleDisplayName='平板控制',CFBundleDevelopmentRegion='zh_CN',CFBundlePackageType='APPL',
    CFBundleShortVersionString='1.0',CFBundleVersion='1',NSHighResolutionCapable=True,
    NSPrincipalClass='NSApplication',LSMinimumSystemVersion='27.0')))
run('codesign','--force','--sign','-','--pagesize','4096',app)
run('codesign','--verify','--strict',app)
info=subprocess.run(['codesign','-dvvv',app],capture_output=True,text=True,check=True)
h=re.search(r'^CDHash=([0-9a-f]{40})$',info.stderr,re.M)[1]
(out/'trust.json').write_text(json.dumps(dict(cdhash=h))+'\n')
print('Tablet controls signed',h)
