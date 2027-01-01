"""Read-only HES-D243 Fastboot profile and A-slot retry report."""
import argparse
import json
import re
import subprocess
from cycle146 import retries
from fastboot_lab import check, present

def read_only(*args):
    if args != ("devices",) and not (len(args)==4 and args[0]=="-s" and args[2]=="getvar"):
        raise ValueError("only devices and getvar are supported")
    return subprocess.check_output(["fastboot",*args],text=True,stderr=subprocess.STDOUT,timeout=6)

def sample(serial,call=read_only):
    if not re.fullmatch("[A-Za-z0-9_-]+",serial) or not present(serial,call):
        raise ValueError("target absent")
    check(serial,call)
    left=retries(serial,call,allow_zero=True)
    if not present(serial,call):
        raise ValueError("target disconnected")
    check(serial,call)
    if retries(serial,call,allow_zero=True)!=left:
        raise ValueError("A-slot state changed")
    return dict(product="canoe",slot="a",successful=False,unbootable=False,
                retries=left,exhausted=left==0)

if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--serial",required=True)
    args=parser.parse_args()
    try:
        status=sample(args.serial)
    except (ValueError,subprocess.SubprocessError,OSError) as exc:
        parser.error(str(exc))
    print(json.dumps(status))
    raise SystemExit(2 if status["exhausted"] else 0)
