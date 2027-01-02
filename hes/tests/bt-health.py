"""Use the parser produced by the same generator that builds the boot image."""
import os,runpy,subprocess,sys,tempfile
from pathlib import Path
with tempfile.TemporaryDirectory() as name:
    work=Path(name)
    os.environ['HES_DAILY_WORK']=str(work)
    src=runpy.run_path('hes/daily/build.py')['bluetooth']()
    assert src.count('armcpu_spi_attach(kBtIntid')==1
    assert src.index('if (b->irqAttached)return 0;') < src.index('armcpu_spi_attach(kBtIntid')
    assert 'return 10; // isolate' in src and 'btFailed(10)' not in src
    def part(a,b):
        start=src.index(a)
        return src[start:src.index(b,start)]
    (work/'bt-worker.inc').write_text(part('struct BtH4Parser {','using BtTxFramer')+
        part('static hes::BtHealth observedBt','// Inject a synthetic LE')+
        part('static bool hesHciReset','static bool hesHciVersion'))
    (work/'bt-discovery.inc').write_text(part('struct BtH4Parser {','using BtTxFramer')+
        part('static hes::BtHealth observedBt','// Inject a synthetic LE')+
        src[src.index('extern "C" int hes_bt_private_ack('):])
    subprocess.run([sys.executable,'-B','hes/tests/bt-bridge.py',work],check=True)
    exe=work/'bt-health'
    services=Path('hes/daily/HesServices.cpp').read_text()
    start=services.index('void btSnapshot(unsigned sec){')
    (work/'bt-snapshot.inc').write_text(services[start:services.index('// Re-emit snapshots',start)])
    subprocess.run(['xcrun','clang++','-std=c++17','-O1','-Wall','-Wextra','-Werror',
        '-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(work),
        'hes/tests/bt-snapshot.cpp','-o',exe],check=True)
    subprocess.run([exe],check=True)
    subprocess.run(['xcrun','clang++','-std=c++17','-O1','-Wall','-Wextra','-Werror',
        '-fsanitize=address,undefined','-fno-sanitize-recover=all','-Ihes/daily',
        'hes/tests/bt-recovery.cpp','-o',exe],check=True)
    subprocess.run([exe],check=True)
    subprocess.run(['xcrun','clang++','-std=c++17','-O1','-Wall','-Wextra','-Werror',
        '-fsanitize=address,undefined','-fno-sanitize-recover=all','-Ihes/daily','-I'+str(work),
        'hes/tests/bt-health.cpp','-o',exe],check=True)
    subprocess.run([exe],check=True)
    subprocess.run(['xcrun','clang++','-std=c++17','-O1','-Wall','-Wextra','-Werror',
        '-fsanitize=address,undefined','-fno-sanitize-recover=all','-Ihes/daily','-I'+str(work),
        'hes/tests/bt-discovery.cpp','-o',exe],check=True)
    subprocess.run([exe],check=True)
