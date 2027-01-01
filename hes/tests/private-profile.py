"""Offline synthetic inputs only. No tablet, interfaces, SSID or real keys."""
from pathlib import Path
import os,runpy,sys,tempfile
root=Path(__file__).resolve().parents[1]
network=runpy.run_path(str(root/'daily/network.py'))
identity=runpy.run_path(str(root/'daily/identity.py'))
def rejects(fn,*args):
    try:fn(*args)
    except (ValueError,RuntimeError,OSError):return
    raise AssertionError('malformed input accepted')

def run(p):
    profile=network['profile']
    valid=network['valid']
    load=network['read_private']
    test=profile('测试'*5,'synthetic guest input')
    assert valid(test) and len(test)==101 and b'synthetic' not in test
    for name,secret in (('','12345678'),('A'*33,'12345678'),('a','abc'),('a','\t'*64),
                        ('bad\nname','12345678'),('a','12345678\0'),('b','12345678\r')):
        rejects(profile,name,secret)
    for offset,value in ((0,0),(4,0),(4,33),(5,13),(35,1),(36,1),(37,0),(100,255)):
        broken=bytearray(test);broken[offset]=value
        assert not valid(broken)
    assert not valid(test[:-1]) and not valid(test+b'\0')
    file=p/'personal.bin'
    os.environ.pop('HES_WIFI_PERSONAL',None)
    assert load(p) is None
    file.write_bytes(test)
    rejects(load,p)
    os.environ['HES_WIFI_PERSONAL']='1'
    assert load(p)==test
    file.chmod(0o644);rejects(load,p);file.chmod(0o600)
    extra=p/'duplicate'
    os.link(file,extra);rejects(load,p);extra.unlink()
    file.rename(extra);file.symlink_to(extra);rejects(load,p);file.unlink();extra.unlink()
    file.write_bytes(test[:-1]);rejects(load,p);file.unlink()
    file.symlink_to(extra)
    os.environ.pop('HES_WIFI_PERSONAL',None)
    rejects(load,p)
    file.unlink()

    nvm=identity['nvm']
    stock=(root.parent/'private/hes-android/stock-117/tree/vendor/bt_firmware/image/hmtnv20.b2e').read_bytes()
    os.environ.pop('HES_BT_PERSONAL',None)
    assert nvm(p,stock)==stock
    for bad in (stock[:-1],bytes(len(stock)),stock[:6]+b'\xff\xff'+stock[8:]):
        rejects(nvm,p,bad)
    f=p/'controller.bin'
    fake=bytes.fromhex('060102030405')
    f.write_bytes(fake)
    rejects(nvm,p,stock)
    os.environ['HES_BT_PERSONAL']='1'
    result=nvm(p,stock)
    assert result[92:98]==fake[::-1] and result[:92]==stock[:92] and result[98:]==stock[98:]
    for bad in (bytes(6),bytes([255])*6,bytes([1])*6,bytes(7),bytes.fromhex('020000000000')):
        f.write_bytes(bad);rejects(nvm,p,stock)
    f.write_bytes(fake)
    os.link(f,extra);rejects(nvm,p,stock);extra.unlink()
    f.chmod(0o640);rejects(nvm,p,stock)
    print('HES private/generic isolation, permissions, malformed profiles and Hamilton TLVs OK')

os.umask(0o077)
with tempfile.TemporaryDirectory(dir=sys.argv[1]) as d:run(Path(d))
