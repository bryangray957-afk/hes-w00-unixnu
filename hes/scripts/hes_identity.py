"""Publish the HES display identity without changing the OS compatibility model."""
from pathlib import Path
import hashlib
import json
import os
import re
import stat

ROOT=Path(__file__).resolve().parents[2]
MODEL='HES-W00'
PRODUCT='荣耀WIN平板'
CHIP='Qualcomm Snapdragon 8 Elite Gen 5'
FIELDS={'product-name':PRODUCT,'product-description':PRODUCT+' ('+MODEL+')','product-soc-name':CHIP}

def private_file(path):
    if not path.is_absolute() or path.resolve()!=path:
        raise ValueError('unexpected HES identity path')
    fd=os.open(path,os.O_RDONLY|os.O_NOFOLLOW|os.O_CLOEXEC|os.O_NONBLOCK)
    try:
        st=os.fstat(fd)
        if (not stat.S_ISREG(st.st_mode) or st.st_nlink!=1 or st.st_uid!=os.getuid()
                or st.st_mode&0o077 or not 0<st.st_size<=65536):
            raise ValueError('expected an owner-only HES record')
        raw=os.read(fd,65537)
        if len(raw)!=st.st_size:
            raise ValueError('incomplete HES identity record')
        return raw
    finally:
        os.close(fd)

def unique_fields(items):
    result=dict(items)
    if len(result)!=len(items):raise ValueError('ambiguous identity record')
    return result

def unit(env,root=ROOT):
    # Only a local paired fastboot-lab probe is accepted. Neither a
    # serial on the command line nor a generated fallback is supported.
    name=env.get('HES_UNIT_RECORD')
    if not name:return None
    if not isinstance(name,str) or not re.fullmatch(r'[0-9]{16,20}-probe\.jsonl',name):
        raise ValueError('invalid HES probe name')
    try:
        raw=private_file(root/'private/fastboot-lab'/name)
        rows=[json.loads(line,object_pairs_hook=unique_fields) for line in raw.splitlines()]
        if not all(isinstance(r,dict) for r in rows) or any(
                'serial' in r or r.get('event')=='start' for r in rows[1:]):
            raise ValueError
        row=rows[0]
        serial=row['serial']
        digest=json.loads(private_file(root/'private/hes16/usb-fastboot-target.json'),
                          object_pairs_hook=unique_fields)['serial_sha256']
        if (row.get('mode')!='probe' or row.get('event')!='start'
                or not isinstance(serial,str) or not re.fullmatch('[A-Za-z0-9]{16}',serial)
                or hashlib.sha256(serial.encode('ascii')).hexdigest()!=digest):
            raise ValueError
        return serial.encode('ascii')+b'\0'
    except (OSError,KeyError,IndexError,TypeError,ValueError,RecursionError):
        raise ValueError('invalid or unpaired private HES identity record') from None

def configure(board,env):
    adt=board['adt']
    if board['board']['name']!='hes' or board['board']['soc']!='SM8850P' or 'root' in adt:
        raise ValueError('unexpected HES desktop identity')
    product=adt['product'].setdefault('string',{})
    if FIELDS.keys() & product.keys():raise ValueError('conflicting product strings')
    product.update(FIELDS)
    adt['chosen']['string']['hes-display-model']=MODEL
    adt['root']={'string':{'manufacturer':'HONOR'}}
    serial=unit(env)
    if serial is not None:
        adt['root']['bytes']={'hes-unit-serial':serial.hex()}

def verify(nodes,env):
    root,chosen,product=nodes[()],nodes['chosen',],nodes['product',]
    if (root.get('model')!=b'Mac17,11\0' or root.get('target-type')!=b'K114c\0'
            or not root.get('compatible',b'').startswith(b'K114cAP\0')
            or root.get('manufacturer')!=b'HONOR\0' or 'serial-number' in root
            or 'mlb-serial-number' in root or product.get('fdr-product-type')!=b'Mac17,11\0'
            or chosen.get('hes-display-model')!=MODEL.encode()+b'\0'
            or any(product.get(k)!=v.encode()+b'\0' for k,v in FIELDS.items())):
        raise ValueError('HES product or compatibility binding changed')
    serial=unit(env)
    if root.get('hes-unit-serial')!=serial:
        raise ValueError('unexpected serial binding in packed HES device tree')
    return 'HES-W00 product and Snapdragon display, boot compatibility retained, '+(
        'paired serial verified' if serial else 'no private serial')
