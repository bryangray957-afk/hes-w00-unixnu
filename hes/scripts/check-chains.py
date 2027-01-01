from pathlib import Path
import struct,sys,collections
b=Path(sys.argv[1]).read_bytes()
def read(f,p):return struct.unpack_from('<'+f,b,p)
p=32
segs=[];sections={}
for _ in range(read('I',16)[0]):
 c,n=read('II',p)
 if c==0x19:
  segs.append(read('16sQQQQ',p+8))
  for j in range(read('I',p+64)[0]):
   name,va,size=read('16s16xQQ',p+72+j*80)
   sections[name.rstrip(bytes(1))]=(va,size)
 if c==0x80000034:fix=read('I',p+8)[0]
 p+=n
base=segs[0][1]
assert read('I',fix+16)[0]==0
start=fix+read('I',fix+4)[0]
counts=collections.Counter(); targets={}
for i in range(read('I',start)[0]):
 d=read('I',start+4+4*i)[0]
 if not d:continue
 q=start+d
 pg,fmt,vo,pc=read('HHQ4xH',q+4)
 name,va,sz,fo,fs=segs[i]
 assert vo==va-base and fmt==7 and pg==4096
 for j in range(pc):
  k=read('H',q+22+2*j)[0]
  if k==65535:continue
  while True:
   assert k<pg and j*pg+k+8<=fs,(name,k,j,fs,pg)
   v=read('Q',fo+j*pg+k)[0]
   assert not v>>62&1
   auth=v>>63
   counts[auth,0 if auth else (v>>43)&255]+=1
   targets[va+j*pg+k]=base+(v&((1<<(32 if auth else 43))-1))
   step=(v>>51)&2047
   if not step:break
   k+=4*step
print(counts)
a,n=sections[b'__static_ifinit']
for x in range(a,a+n,8):print(hex(x),hex(targets[x]))
assert n and n%8==0 and counts[1,0] and counts[0,0]
assert sum(counts.values())==len(targets)==counts[0,0]+counts[1,0]
assert sections[b'__thread_starts'][1]==0
assert all(any(s<=t<s+size for name,s,size,_,_ in segs) for t in targets.values())
text=next(s for s in segs if s[0].rstrip(bytes(1))==b'__TEXT_EXEC')
assert all(text[1]<=targets[x]<text[1]+text[2] for x in range(a,a+n,8))
print('All chain targets and static_if initializer addresses verified')
