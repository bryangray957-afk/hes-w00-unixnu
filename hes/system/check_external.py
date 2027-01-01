"""M6sKO1 dry layout check. A live scan requires separately authorized KBL."""
import hashlib,json
import kbl_store_digest as k
from store_history import audit,overlap
from verify_root import require,work

start=5242880
size=62717952
end=start+size//k.B

def layout():
    side=work.parent/'ufs-active.M6sKO1/external/hes-data.bin'
    require(side.stat().st_size==size and hashlib.sha256(side.read_bytes()).hexdigest()==
        '748b039316d268dfb1a8b31d66445881c5bfbdfe4f86a4363cec44580a14f961','sidecar changed')
    hist=audit()
    a,b=k.begin+start,k.begin+end
    require(hist['root'][1]+1024<=a<b<hist['data'][0],'collision')
    for row in hist['snapshots']:
        require(not overlap(row['former_tail_entries'],a,b),'historical allocation')
    return dict(lba=[a,b],bytes=size,exclusive_end=True,write_authorized=False)

def scan(send):
    report=layout()
    k.header(send)
    covered=0
    for off in range(start,end,4096):
        n=min(4096,end-off)
        digest=k.external_chunk(send,off,n)
        require(digest==hashlib.sha256(bytes(n*k.B)).hexdigest(),'nonzero chunk, stop')
        covered+=n*k.B
    k.header(send)
    require(covered==size,'short scan')
    return dict(report,all_zero=True,ownership='unconfirmed')

if __name__=='__main__':
    print(json.dumps(layout()))
