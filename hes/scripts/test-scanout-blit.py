"""Regenerate or verify the two native-linear A840 display blits, offline."""
import argparse
from pathlib import Path
from runpy import run_path
import re
import shutil
import subprocess as sp
import tempfile

root = Path(__file__).resolve().parents[2]
gpu = root/'hes/gpu'
target = gpu/'HesScanoutBlit.h'


def check_publication():
    """Run the actual Adreno buffer bounds check on the presenter's two lengths."""
    memory=(root/'upstream/drivers/Adreno740/NativeAdrenoMemory.cpp').read_text()
    publish=memory.split('IOReturn NativeAdrenoMemory::publishForDevice(',1)[1]
    guard,=[x.strip() for x in publish.split('\n}',1)[0].splitlines() if 'kIOReturnBadArgument' in x]
    source=(gpu/'scanout_blit.inc').read_text()
    alloc,=re.findall(r'allocate\(ib,commands,(\d+),1\)',source)
    size,=re.findall(r'ib.memory.publishForDevice\(0,(.*?),false,true,NativeAdrenoPhaseWrite\)',source)
    job,=re.findall(r'job.bytes=([^;]+);',source)
    return '''
constexpr bool allowed(size_t offset,size_t bytes,size_t bytes_){
    constexpr bool kIOReturnBadArgument=false;
    %s
    return true;
}
constexpr size_t allocated=%s;
constexpr size_t submitted=%s;
constexpr size_t cleaned=%s;
static_assert(submitted==hesblit::words*4 && submitted<=cleaned);
static_assert(allowed(0,cleaned,allocated));
static_assert(!allowed(0,1336,4096)); // QPhnFc failed before the first GPU submission.
''' % (guard,alloc,job.replace('words','hesblit::words'),
       size.replace('ib.memory.bytes()','allocated').replace('words','hesblit::words'))


def check_completion():
    """Exercise the presenter's actual post-wait gate with single-ring HWSCHED."""
    driver=(root/'upstream/drivers/Adreno740/NativeAdrenoSubmit.cpp').read_text()
    driver=run_path(str(gpu/'deferred.py'))['instrument_submit'](driver)
    source=(gpu/'scanout_blit.inc').read_text()
    gate=source.split('rc=g.submit->wait(',1)[1].split('if(',1)[1].split('){',1)[0]
    progress=driver.split('bool NativeAdrenoSubmit::fenceProgress(',1)[1].split('\n}',1)[0]
    status=driver.split('bool NativeAdrenoSubmit::softwareFenceStatus(',1)[1].split('\n}',1)[0]
    return '''
struct Ring {
    uint32_t seq=6,done=6;
    bool error=false;
    int fenceValue(uint32_t *out){*out=done;return error;}
    uint32_t lastSubmitted() const{return seq;}
};
struct Submit {
    Ring hw,other;
    Ring *ring(unsigned i){assert(i==0);return &hw;}
    const Ring *ring(unsigned i) const{assert(i<ring_count_);return i?&other:&hw;}
    struct Job {bool active;uint32_t fence,ring;} jobs_[2]={{false,6,0},{}};
    bool attached_=true, poisoned_=false;
    uint32_t ring_count_=1,fence_issued_=0;
    unsigned outstanding() const{return unsigned(jobs_[0].active)+jobs_[1].active;}
    unsigned recoveryEpoch() const{return 1;}
    bool poisoned() const{return poisoned_;}
    bool fenceProgress(%s
    }
    bool softwareFenceStatus(%s
    }
};
static void check_completion(){
    Submit s;
    struct {Submit *submit;} g{&s};
    auto accepted=[&](int rc=0,unsigned epoch=1,uint32_t fence=6){
        uint32_t issued=0,retired=0,done[2]={};
        return !(%s);
    };
    // MNBEDh: firmware retired f=6, while the unused preemption counter stayed zero.
    assert(accepted() && !accepted(1) && !accepted(0,2) && !accepted(0,1,0));
    s.hw.done=5;assert(!accepted());
    s.hw.done=6;s.hw.seq=7;assert(!accepted());
    s.hw.seq=6;s.hw.error=true;assert(!accepted());
    s.hw.error=false;s.jobs_[0].active=true;assert(!accepted());
    s.jobs_[0].active=false;s.poisoned_=true;assert(!accepted());

    // Read the software status used by Metal. EOP alone is insufficient:
    // a completed job awaiting cache acquisition must still block the prefix.
    s.poisoned_=false;
    auto status=[&](unsigned issued,unsigned retired,unsigned r0,unsigned r1){
        uint32_t sub=0,done=0,rings[2]={};
        assert(s.softwareFenceStatus(&sub,&done,rings));
        assert(sub==issued && done==retired && rings[0]==r0 && rings[1]==r1);
    };
    status(6,6,6,6);
    s.jobs_[0].active=true;status(6,5,5,5);
    s.jobs_[1]={true,4,0};status(6,3,3,3);
    s.jobs_[1].active=false;s.jobs_[0].active=false;
    s.hw.seq=0;status(0,0,0,0);
    s.hw.seq=0x80000001u;status(0x80000001u,0x80000001u,0x80000001u,0x80000001u);
    s.ring_count_=2;s.hw.seq=6;s.other.seq=9;s.fence_issued_=9;
    s.jobs_[1]={true,9,1};status(9,8,6,8);
}
''' % (progress,status,gate)


def generate(emit):
    # Verify every permitted source/destination pair against the actual emitter.
    streams = {(f,s,d): [int(x,16) for x in emit(f,s,d).strip().rstrip(',').split(',')]
               for f in range(2) for s in range(3) for d in range(3)}
    ref = streams[1,1,0]
    assert 0 < len(ref) <= 1024 and all(len(v) == len(ref) for v in streams.values())
    src, dst = ref.index(0x54000000), ref.index(0x58000000)
    assert ref[src-3] == 0x48b2c085 and ref[dst-2] == 0x408c1704
    assert not ref[src+1] and not ref[dst+1] and ref.count(0x702c0001)==1
    for (f,s,d), stream in streams.items():
        expected = streams[f,1,0].copy()
        expected[src] = 0x52000000 + (s << 25)
        expected[dst] = 0x58000000 + (d << 25)
        assert stream == expected
    body = """// Generated by hes/scripts/test-scanout-blit.py with the HES Gen8 PM4 emitter.
// Linear A2D copy only. Cache barriers before and after, no shader or CPU pixels.
#pragma once
#include <stdint.h>
namespace hesblit {
constexpr unsigned inputs=3, outputs=3, stride=1u<<25;
constexpr uint32_t source(unsigned i){return 0x52000000u+i*stride;}
constexpr uint32_t target(unsigned i){return 0x58000000u+i*stride;}
constexpr unsigned words=%d;
inline bool encode(uint32_t *ib,bool half,unsigned in,unsigned out){
    if(!ib || in>=inputs || out>=outputs)return false;
    static constexpr uint32_t rgba16[words]={
""" % len(ref)
    for i in range(0,len(ref),6):
        body += '        '+','.join(f'0x{x:08x}' for x in ref[i:i+6])+',\n'
    body += '''    };
    for(unsigned i=0;i<words;++i)ib[i]=rgba16[i];
    if(!half){
'''
    for i,(x,y) in enumerate(zip(ref,streams[0,1,0])):
        if x!=y:
            body += f'        ib[{i}]=0x{y:08x};\n'
    return body+'''    }
    ib[%d]=source(in);
    ib[%d]=target(out);
    return true;
}
}
''' % (src,dst)


def verify(path, write):
    pm4 = path/'cpp/pm4-a740'
    shutil.copytree(root/'NativeMetal/cpp/pm4-a740',pm4)
    for patch in ('render','gmem'):
        sp.run(['git','apply','--include=cpp/pm4-a740/*',gpu/f'hes-a840-{patch}.patch'],cwd=path,check=True)
    fixture = (pm4/'tests/pm4_a740_test.cpp').read_text()
    src = fixture[fixture.index('#include'):fixture.index('// Last value written')]
    src += fixture[fixture.index('NmResourceDescriptor make_res('):fixture.index('void test_standalone_scanout()')]
    src += (root/'hes/tests/scanout-blit.cpp').read_text()
    (path/'emit.cc').write_text(src)
    files = [pm4/x for x in (pm4/'sources.txt').read_text().splitlines()
             if x.startswith('src/') and not x.endswith('_g7.cpp')]
    flags = ['clang++','-std=c++20','-DNM_HES_A840_ONLY=1','-I',root/'NativeMetal/schema/include',
             '-I',pm4/'include','-I',pm4/'third_party/mesa-registers/generated','-I',pm4/'third_party/mesa-registers']
    sp.run([*flags,'emit.cc',*files,'-o','emit'],cwd=path,check=True)
    def emit(*args):
        return sp.check_output([path/'emit',*map(str,args)],text=True)
    header = generate(emit)
    if write:
        target.write_text(header)
    assert header==target.read_text()
    # Also execute the deployed encoder. Comparing the generator's text alone
    # cannot catch an inverted format branch or a bad runtime slot calculation.
    (path/'check.cpp').write_text(r'''
#include <cassert>
#include <cstdio>
#include <stddef.h>
#include "HesScanoutBlit.h"
''' + check_publication() + check_completion() + r'''
int main(){
    check_completion();
    uint32_t ib[1024]={};
    using namespace hesblit;
    assert(!encode(nullptr,true,0,0) && !encode(ib,true,inputs,0) && !encode(ib,false,0,outputs));
    for(unsigned f=0;f<2;f++)for(unsigned s=0;s<inputs;s++)for(unsigned d=0;d<outputs;d++){
        assert(encode(ib,f,s,d));
        for(unsigned i=0;i<words;++i)printf("%08x ",ib[i]);
        puts("");
    }
}
''')
    sp.run(['clang++','-std=c++17','-I',gpu,'check.cpp','-o','check'],cwd=path,check=True)
    rows = sp.check_output([path/'check'],text=True).splitlines()
    assert len(rows)==18
    for k,row in enumerate(rows):
        ref = emit(k//9,k//3%3,k%3)
        assert [int(x,16) for x in row.split()]==[int(x,16) for x in ref.strip().rstrip(',').split(',')]
    print('A840 scanout verified against 18 NativeMetal Gen8 copy streams')


if __name__=='__main__':
    args=argparse.ArgumentParser(description=__doc__)
    args.add_argument('--write',action='store_true')
    opts=args.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        verify(Path(temp),opts.write)
