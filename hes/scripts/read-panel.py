# /// script
# requires-python = ">=3.10"
# dependencies = ["zxing-cpp>=2.2", "pillow>=10"]
# ///
"""uv run hes/scripts/read-panel.py photo.jpg [more photos ...]"""
import argparse
import json
import re
from PIL import Image, ImageOps
import zxingcpp

FIELDS = ('sample window_samples elapsed_ms flips_per_s min_flips_per_s ws_per_s '
          'active_hid_per_s ws_hid_errors wait_ms wait_timeouts ufs_cmd_per_s '
          'preempt_overruns load_0_5_pct load_6_7_pct cpu0_last_mhz cpu1_last_mhz '
          'peak_deci_c gpu_ack_level bw_ack_index vote_result cpu_mode cpu_error').split()

def parse(text):
    if not re.fullmatch(r'HES1(?: [0-9]{1,6}){22}',text) or len(text)>106:
        return None
    v=dict(zip(FIELDS,map(int,text.split()[1:])))
    if not 1<=v['window_samples']<=60 or not v['elapsed_ms']:return None
    for key in ('load_0_5_pct','load_6_7_pct'):
        if v[key]==999:v[key]=None
        elif v[key]>100:return None
    v['gpu_ack_mhz']={3:222,7:422,11:646,13:826,14:902,15:1000}.get(v['gpu_ack_level'])
    v['peak_deci_c']=v['peak_deci_c'] or None
    return v

def read(im):
    seen=set()
    im=ImageOps.exif_transpose(im).convert('L')
    for result in zxingcpp.read_barcodes(im,formats=zxingcpp.BarcodeFormat.QRCode):
        if result.text in seen:continue
        rec=parse(result.text)
        if rec:
            seen.add(result.text)
            yield rec

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('photos',nargs='+')
    ok=True
    for path in parser.parse_args().photos:
        with Image.open(path) as im:
            rows=sorted(read(im),key=lambda row:row['window_samples'])
        if not rows:ok=False
        print(json.dumps({'file':path,'windows':rows},ensure_ascii=False))
    raise SystemExit(0 if ok else 1)
