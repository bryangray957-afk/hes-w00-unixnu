"""Offline verification of KBL chunk coverage. No device commands."""
import argparse
import hashlib
import json
from pathlib import Path
import re
from verify_root import require

def verify(lines,step=4096):
    require(type(step)==int and 0<step<=8192,'invalid step')
    # Derive bounds from D105 partition size, reserve and SHNGDATA v1 layout.
    sector=4096
    pages=16*1024**3//sector
    bitmap=(pages+sector*8-1)//(sector*8)
    end=(256-1)*1024**3//sector
    start=end-pages-bitmap-1
    pos=start
    count=0
    zeros={}
    nonzero=[]
    footer=None
    digest=hashlib.sha256()
    for raw in lines:
        require(footer is None,'extra lines after footer')
        digest.update(raw)
        row=json.loads(raw)
        require(type(row)==dict,'invalid row')
        if pos==end:
            footer=row
            continue
        n=min(step,end-pos)
        require(set(row)=={'offset','count','zero','sha256'},'incomplete row')
        require(type(row['offset'])==type(row['count'])==int and (row['offset'],row['count'])==(pos,n),
                'gap, overlap or unexpected length at '+str(pos))
        require(isinstance(row['sha256'],str) and re.fullmatch('[0-9a-f]{64}',row['sha256']),'invalid SHA-256')
        if n not in zeros:
            h=hashlib.sha256()
            for _ in range(n):h.update(bytes(sector))
            zeros[n]=h.hexdigest()
        matches=row['sha256']==zeros[n]
        require(row['zero'] is matches,'incorrect zero flag')
        if not matches:nonzero.append([pos,pos+n])
        pos+=n
        count+=1
    require(pos==end and footer is not None,'scan did not finish')
    require(footer.get('complete') is True and footer.get('write_authorized') is False
            and footer.get('ownership')=='unknown' and footer.get('blocks')==end-start
            and footer.get('all_chunks_zero') is (not nonzero)
            and footer.get('nonzero_chunks')==len(nonzero),'inconsistent completion record')
    return dict(source='KBL VFS by-name/unixnu',report_sha256=digest.hexdigest(),
                block_bytes=sector,partition_relative_blocks_end_exclusive=[start,end],
                byte_length=(end-start)*sector,chunks=count,final_blocks=(end-start)%step or step,
                all_chunks_match_zero=not nonzero,nonzero_chunk_ranges=nonzero,
                write_authorized=False,ownership='unknown')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('report',type=Path)
    p.add_argument('--blocks',type=int,default=4096)
    a=p.parse_args()
    with a.report.open('rb') as f:print(json.dumps(verify(f,a.blocks),indent=2))
