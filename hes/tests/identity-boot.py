"""Replay both XNU publication callbacks in ARM startup order with synthetic data."""
import argparse
from pathlib import Path
import os
import subprocess
import tempfile

patch=Path(__file__).resolve().parents[1]/'patches/xnu/hes-early-serial.patch'
expert='iokit/Kernel/IOPlatformExpert.cpp'

def block(source,name):
    start=source.index(name)
    return source[start:source.index('\n}',start)+2]

def replay(tree):
    boot=(tree/'pexpert/arm/pe_init.c').read_text()
    assert boot.index('InitIOKit(PE_state.deviceTreeHead);')<boot.index('ConfigureIOKit();')<boot.index('StartIOKitMatching();')
    io=(tree/'iokit/Kernel/IOStartIOKit.cpp').read_text()
    assert 'gRootNub->configureDefaults();' in block(io,'\nConfigureIOKit(void)\n{')
    with tempfile.TemporaryDirectory() as temp:
        target=Path(temp)/expert
        target.parent.mkdir(parents=True)
        target.write_bytes((tree/expert).read_bytes())
        applied='hes_publish_unit(' in target.read_text()
        subprocess.run(['git','apply',*(['-R'] if applied else []),str(patch)],cwd=temp,check=True)
        old,new=(target.read_text(),(tree/expert).read_text()) if applied else ((tree/expert).read_text(),target.read_text())
        for current,src in enumerate((old,new)):
            callbacks=block(src,'bool gIOPlatformUUIDAndSerialDone = false;\n\n' if not current else
                              'static void\nhes_publish_unit(IORegistryEntry *root)\n{')
            if current:
                callbacks='bool gIOPlatformUUIDAndSerialDone = false;\n'+callbacks+'\n'+block(src,'void\nIOPlatformExpert::publishPlatformUUIDAndSerial( void )')
            callbacks+='\n'+block(src,'void\nIOPlatformExpertDevice::configureDefaults( void )')
            code=(Path(__file__).with_suffix('.cpp')).read_text().replace('/* XNU_CALLBACKS */',callbacks)
            exe=Path(temp)/'identity'
            subprocess.run([os.getenv('CXX','clang++'),'-std=c++17','-Wall','-Wextra','-Werror',
               '-fsanitize=address,undefined','-fno-sanitize-recover=all',f'-DMODERN={current}',
               '-x','c++','-','-o',exe],input=code,text=True,check=True)
            subprocess.run([exe],check=True)
    print('XNU identity: old missing serial reproduced, early/late callbacks, UUID and conflicting data checked')

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('tree',type=Path)
    replay(parser.parse_args().tree)
