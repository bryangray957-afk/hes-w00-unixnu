from pathlib import Path
import subprocess, tempfile, io
from PIL import Image
from read154 import photo,decode_live_db,dc_stripe
import zxingcpp
with tempfile.TemporaryDirectory() as d:
    exe=Path(d)/'render'
    subprocess.run(['xcrun','clang++','-std=c++17','-fsanitize=address,undefined',
                    'hes/display/test-liveqr243.cpp','-o',exe],check=True)
    for busy in (False,True):
        raw=subprocess.check_output([exe]+(['busy'] if busy else []))
        frame=Image.open(io.BytesIO(raw))
        for name,im in [('both',frame),('left',frame.crop((0,0,720,2304))),
                         ('right',frame.crop((720,0,1440,2304))),('small',frame.resize((720,1152)))]:
            path=Path(d)/'frame.png'
            im.save(path)
            data=photo(path)
            assert ('revision' in data)==(name!='right')
            if name=='left':
                assert 'live_de' not in data
                continue
            assert data['dc_stripe']['first_poll']==('busy' if busy else 'idle'),data['dc_stripe']
            live=data['live_de']
            assert '01' not in live['fields'] and '16' not in live['fields']
            trace=live['ep0_trace']
            assert trace['reads'][0]==dict(active=busy,status=0)
            assert trace['command_returned']==(not busy)
            assert trace['error']==(None if busy else False)
            assert trace['reads'][3]==(None if busy else dict(active=False,status=2))
            assert set(('26','D8005','6801A','IRQ1C','DMAF','SIDES1'))<=set(live['fields']),live
            assert ('F0000' in live['fields'])!=busy
            assert live['decoded']['bars']['first_poll']==('gold' if busy else 'cyan')
        pos,=[s.position for s in zxingcpp.read_barcodes(frame) if s.bytes.startswith(b'HES2DE')]
        # Model a partial third stripe, a missing stripe, two bright lanes and clipping.
        test=frame.copy()
        test.paste(20,(1200,1656,1392,1666))
        assert dc_stripe(test,pos)['first_poll']==('busy' if busy else 'idle')
        for value in (20,220):
            test.paste(value,(1200,1654,1392,1666))
            assert dc_stripe(test,pos)['first_poll']=='unknown'
        assert dc_stripe(frame.crop((0,0,1300,2304)),pos)['first_poll']=='unknown'
        code,=[s.bytes for s in zxingcpp.read_barcodes(frame) if s.bytes.startswith(b'HES2DE')]
        try:decode_live_db(code[:-1]+(b'1' if code[-1:]==b'0' else b'0'))
        except ValueError:pass
        else:raise AssertionError('CRC accepted')
print('DE dual QR, single-side recovery, half resolution, CRC, busy/idle and zero result passed')
