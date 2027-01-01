"""Cross-check the HES D105 transfer log against the local image. Does not access the device."""
from verify_root import image, work, M, require, hashlib, json

def receipt():
    records = (work/'deploy/transfer.log').read_text().splitlines()
    require(records[-1]=='complete', 'incomplete transfer')
    rows = [line.split() for line in records if line.startswith('verified ')]
    require(rows and int(rows[-1][1])==0, 'header was not committed last')
    full = hashlib.sha256()
    expected = 0
    with image.open('rb') as src:
        for _, offset, length, digest, seconds in sorted(rows,key=lambda r:int(r[1])):
            length = int(length)
            require(int(offset)==expected and 0<length<=128*M, 'gap, duplicate or overlap')
            buf = src.read(length)
            require(len(buf)==length and hashlib.sha256(buf).hexdigest()==digest,'local chunk mismatch')
            full.update(buf)
            expected+=length
    require(expected==image.stat().st_size==17603493888,'incomplete coverage')
    require(records[-2]=='full '+full.hexdigest(), 'device digest mismatch')
    return dict(device='HES-W00', partition='unixnu', partition_number=65,
                partuuid='9c30cab1-655f-4d25-8314-3a7a190cdd87',
                image=image.name, verified_bytes=expected, chunks=len(rows), sha256=full.hexdigest(),
                remaining_bytes=256*1024**3-expected, formatted_data_volume=False)

if __name__=='__main__':
    print(json.dumps(receipt(),indent=2))
