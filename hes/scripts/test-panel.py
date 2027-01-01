# /// script
# requires-python = ">=3.10"
# dependencies = ["zxing-cpp>=2.2", "pillow>=10"]
# ///
import io, subprocess, tempfile,runpy
from pathlib import Path
from PIL import Image
here=Path(__file__).resolve().parent
decoder=runpy.run_path(str(here/'read-panel.py'))
assert decoder['parse']('HES1 OVERFLOW') is None
with tempfile.TemporaryDirectory() as d:
    exe=Path(d)/'panel'
    subprocess.run(['xcrun','clang++','-std=c++17','-fsanitize=address,undefined',
        '-Wall','-Wextra','-Werror','-I',here.parent/'display',here.parent/'tests/panel.cpp','-o',exe],check=True)
    base=Image.open(io.BytesIO(subprocess.check_output([exe])))
    for im in (base,base.resize((720,166)),base.rotate(5,expand=True),base.transpose(Image.Transpose.ROTATE_90)):
        data={v['window_samples']:v for v in decoder['read'](im)}
        assert set(data)=={5,60},data
        assert data[5]['flips_per_s']==12 and data[60]['flips_per_s']==28
        assert data[60]['min_flips_per_s']==12 and data[60]['gpu_ack_mhz']==646
        assert data[5]['wait_ms']==30 and data[60]['wait_ms']==855
        assert data[60]['load_6_7_pct']==72 and data[5]['peak_deci_c']==598
    print('Panel: 65 samples, ring wrap, two QR windows, tilt, rotation and half size OK')
