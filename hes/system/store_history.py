"""Offline comparison of HES D105 records. Never decides live ownership."""
import hashlib
import json
import re
import uuid
from struct import unpack_from

import plan256
from check256 import verify_crc
from deploy_receipt import receipt
from verify_root import require, work

run=work/'plan256/run'
B=4096
origin=4573184
main=origin+297472
keep,total=102812,233884
begin,end=main+512*keep,main+512*total
stop=end-262144
first=stop-4194304-128-1

def gpt(primary,backup):
    require(len(primary)==6*B and len(backup)==512*B,'GPT snapshot length')
    entries=primary[2*B:]
    require(entries==backup[:4*B],'GPT mirrors disagree')
    a=plan256.validate(primary[B:2*B],entries,0)
    b=plan256.validate(backup[-B:],entries,1)
    require(a==b and a[1][63]==('userdata',origin,begin-1) and
            a[1][65]==('unixnu',begin,end-1),'partition identity')
    require(uuid.UUID(bytes_le=entries[8208:8224])==uuid.UUID('9c30cab1-655f-4d25-8314-3a7a190cdd87'),'PARTUUID')
    return a[1][65]

def geometry(path,prefix,count):
    fields=dict(re.findall(r'^'+prefix+r'_SB([01]_[A-Z0-9_]+)=(\d+)$',path.read_text(),re.M))
    for i in ('0','1'):
        for field,value in dict(CRC_VALID=1,LOG_BLOCK_SIZE=12,LOG_BLOCKS_PER_SEGMENT=9,
                                BLOCK_COUNT=297472+count*512,MAIN_BLOCK=297472,
                                MAIN_SEGMENTS=count,SIT_BLOCK=1536,SIT_SEGMENTS=18).items():
            require(fields.get(i+'_'+field)==str(value),'superblock '+i+' '+field)

def journal(cp):
    require(len(cp) in (5*B,6*B) and cp[:B]==cp[-B:],'checkpoint copies')
    verify_crc(cp[:B],4092)
    flags,length,start=unpack_from('<III',cp,132)
    require((flags,length,start) in ((0x52,6,2),(0x46,5,2)) and length*B==len(cp)
            and unpack_from('<III',cp,156)==(576,3264,4092),'unsupported checkpoint')
    offset=2*B+507 if flags&4 else 4*B+3584
    count=unpack_from('<H',cp,offset)[0]
    require(count<=6,'journal length')
    result={}
    for i in range(count):
        k,e=unpack_from('<I74s',cp,offset+2+i*78)
        require(k<keep and k not in result,'unexpected journal entry')
        result[k]=e
    return result

def records(cp,sit):
    require(len(sit)==9216*B,'SIT length')
    updates=journal(cp)
    hits={}
    for k in range(keep,total):
        ix=k//55
        active=(cp[192+ix//8]>>(7-ix%8))&1
        pos=(ix+4608*active)*B+k%55*74
        entry=updates.get(k,sit[pos:pos+74])
        value=unpack_from('<H',entry)[0]
        count=value&1023
        require(value>>10<=5 and count==bin(int.from_bytes(entry[2:66],'big')).count('1'),
                'inconsistent SIT entry '+str(k))
        if count:hits[k]=count
    return hits

def overlap(hits,lo,hi):
    # Conservative at partial segments. Never infer an empty block from a count.
    return sorted(k for k in hits if main+k*512<hi and lo<main+(k+1)*512)

def audit(full=False):
    post=run/'postboot'
    gpt((post/'new-primary.bin').read_bytes(),(post/'new-backup.bin').read_bytes())
    geometry(run/'shrink.log','FS_BEFORE',total)
    geometry(post/'proof','FS_INSPECT',keep)
    r=json.loads((work/'deploy/receipt.json').read_text())
    require(r['verified_bytes']==17603493888 and not r['formatted_data_volume'] and
            r['remaining_bytes']+r['verified_bytes']==(end-begin)*B,'deployment bounds')
    root_end=begin+r['verified_bytes']//B
    require(root_end<first<stop<end,'root collision')
    summary=[]
    for path in (run,post):
        cp=(path/'checkpoint.bin').read_bytes()
        sit=(path/'sit.bin').read_bytes()
        hits=records(cp,sit)
        require(hits=={131371:512,145517:512,145542:509},'historical SIT differs from D105 audit')
        summary.append(dict(checkpoint=unpack_from('<Q',cp)[0],sit_sha256=hashlib.sha256(sit).hexdigest(),
            former_tail_entries=hits,overlap_with_data=overlap(hits,first,stop),
            overlap_with_root=overlap(hits,begin,root_end)))
    if full:require(receipt()==r,'transfer receipt mismatch')
    return dict(historical_only=True,current_occupancy='unknown',write_authorized=False,
                root_digest_rechecked=full,sector_bytes=B,exclusive_end=True,
                unixnu=[begin,end],root=[begin,root_end],data=[first,stop],
                data_offset_bytes=(first-begin)*B,data_length_bytes=(stop-first)*B,
                reserved=[stop,end],snapshots=summary)

if __name__=='__main__':
    import argparse
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--verify-root',action='store_true')
    print(json.dumps(audit(parser.parse_args().verify_root),indent=2))
