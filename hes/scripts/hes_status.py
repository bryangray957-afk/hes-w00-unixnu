"""HES Aqua status item on the temporary Data volume. Keep the deployed seed intact."""
from pathlib import Path
import plistlib
import subprocess

SRC=Path(__file__).resolve().parents[1]/'daily/HesStatus.m'
BINARY=Path('Library/Application Support/HES/HesStatus')
AGENT=Path('Library/LaunchAgents/local.hes.status.plist')
LABEL='local.hes.status'
JOB=dict(Label=LABEL,LimitLoadToSessionType='Aqua',RunAtLoad=True,
         ProcessType='Interactive',ProgramArguments=['/'+str(BINARY)])

def stage(folder):
    exe=folder/BINARY
    job=folder/AGENT
    for path in (exe,job):path.parent.mkdir(parents=True,exist_ok=True)
    subprocess.run(['xcrun','--sdk','macosx','clang','-target','arm64-apple-macos27.0',
                    '-fobjc-arc','-Os','-Wall','-Wextra','-Werror','-Wno-unused-parameter',
                    '-framework','Cocoa','-framework','IOKit',SRC,'-o',exe],check=True)
    subprocess.run(['codesign','--force','--sign','-','--pagesize','4096','--identifier',LABEL,exe],check=True)
    job.write_bytes(plistlib.dumps(JOB))
    return ('Library',folder/'Library')

def verify(folder):
    job=folder/AGENT
    exe=folder/BINARY
    if not exe.is_file() or not job.is_file() or plistlib.loads(job.read_bytes())!=JOB:
        raise ValueError('invalid HES status agent')
    subprocess.run(['codesign','--verify','--strict','-R','=identifier "'+LABEL+'"',exe],check=True)
    data=exe.read_bytes()
    if any(v.encode()+b'\0' not in data for v in (
           'HESGoodixStage','HESGoodixReason','HESGoodixFrames','HESInputDown','HESUSBResult',
           'HESWiFiSession','HESWLAN','HESAutoJoin','HESLux','HESALSSamples','HESALSStage',
           'HESRPC','HESRPCReturn','HESRxKbps','HESTxKbps','HESMHz','HESRSSI','HESPhyTx100K')):
        raise ValueError('missing status keys')
    print('HES Aqua status item, launch agent, touch, WLAN, light and USB readings checked')
