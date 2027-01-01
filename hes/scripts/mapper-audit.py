"""Offline evidence only. Linked drivers do not establish runtime ownership."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess


def entries(raw):
    magic, _, _, kind, count, size = struct.unpack_from("<6I", raw)
    if magic != 0xfeedfacf or kind != 12 or size > len(raw)-32:
        raise ValueError("invalid 64-bit Mach-O fileset")
    pos, end = 32, 32+size
    names = []
    for _ in range(count):
        cmd, length = struct.unpack_from("<II", raw, pos)
        if length < 8 or pos+length > end:
            raise ValueError("invalid load command")
        if cmd == 0x80000035:
            if length < 32:
                raise ValueError("short fileset entry")
            off = struct.unpack_from("<I", raw, pos+24)[0]
            if not 32 <= off < length:
                raise ValueError("invalid name offset")
            stop = raw.index(b"\0", pos+off, pos+length)
            names.append(raw[pos+off:stop].decode())
        pos += length
    if pos != end or not names or len(names) != len(set(names)):
        raise ValueError("inconsistent fileset")
    return names


def audit(work):
    path = work / "kernel.macho"
    raw = path.read_bytes()
    digest = hashlib.sha384(raw).hexdigest()
    if digest != json.loads((work/"ram-manifest.json").read_text())["sha384"][path.name]:
        raise ValueError("RAM manifest mismatch")
    names = entries(raw)
    symbols = subprocess.check_output(["nm","-j","-U",str(path)], text=True).splitlines()
    if not symbols:
        raise ValueError("no defined symbols available")
    return dict(sha384=digest, entries=len(names),
                related_entries=[n for n in names if re.search("dart|mapper|iommu|smmu",n,re.I)],
                mapper_starts=sorted(set(s for s in symbols if re.search(
                    "(dart|mapper|iommu|smmu).*5startEP9IOService$",s,re.I))),
                smmu_symbols=sorted(set(s for s in symbols if "smmu" in s.lower())),
                runtime_owner="unverified")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("work",type=Path)
    print(json.dumps(audit(parser.parse_args().work),indent=2))
