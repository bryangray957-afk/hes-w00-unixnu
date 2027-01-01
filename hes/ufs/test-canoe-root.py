"""Exercise the actual read-only MCQ commands, slot lifetime and page checks."""
from pathlib import Path
import subprocess,tempfile
here=Path(__file__).resolve().parent
mock=(here/'test-canoe-mcq.cpp').read_text().split('struct Feed {')[0]
source=mock+'''
#include "canoe_fixed_map.h"
#include "../system/root_read.h"
using C=RootRead;
''' + (here/'test-canoe-controller.inc').read_text() + r'''
static constexpr unsigned first=57510656;
int main(){
    using Map=FixedMap<C>;
    static uint64_t table[Map::total*512];
    static_assert(Map::total==11 && Map::mapped==1024);
    for(unsigned i=0;i<4;++i){
        memset(table,0,sizeof table);
        auto pa=[&](unsigned s,unsigned j)->uint64_t{
            if(s==15 && j==63 && i<3)return i==0?0:i==1?0x90000000:0xc0400000;
            return 0x90000000ull+4096*(j*C::count+s);
        };
        assert(Map::install(table,0xc0400000,0xbf500000,0xc0500000,32768,pa)==(i==3));
        assert(bool(table[1024+Map::index])==(i==3));
        if(i==3)for(unsigned t=0;t<Map::mapped;++t)
            assert(table[Map::leaf*512+t]==(pa(t/64,t%64)|(3ull<<53)|0xf47));
    }
    CanoePool pool;
    pool.clientSlots=32;
    for(unsigned k=0;k<C::count;k++){
        auto id=pool.submitRoot(first+3*k,3);
        assert(id==31-k && pool.job[id].rootMask==(1u<<k));
    }
    assert(pool.rootUsed==C::all && pool.submitRoot(first,1)==64);
    for(unsigned k=0;k<16;k++){
        auto id=pool.take();
        assert(id==31-k);
        pool.finish(id,64,true);
        if(k%4==1)pool.release(id);
    }
    assert(pool.rootUsed==0xdddd && pool.submitRoot(first,256)==15);
    assert(pool.job[15].rootMask==0x2222 && pool.rootUsed==C::all);
    pool.release(15);
    assert(pool.rootUsed==C::all && pool.take()==15);
    pool.finish(15,64,false);pool.release(15);
    assert(pool.rootUsed==C::all && pool.failed);
    for(unsigned n=0;n<=257;++n){
        unsigned cnt=(n+63)/64;
        assert(C::valid(first,n,(1u<<cnt)-1)==bool(n&&n<=256));
        assert(!C::allowed(61774592,n) && !C::allowed(120162816,n));
        if(n>1)assert(!C::allowed(first+511,n));
    }
    for(unsigned f=0;f<10;++f){
        DataController io;
        CanoeMcq e;
        e.macDepth=32;e.extraMem=io.extra;e.extraBus=io.extension;
        assert(e.start(io) && e.rings==8);
        DataFeed feeds;feeds.p.clientSlots=32;
        for(unsigned k=0;k<32;k++){
            assert(feeds.p.submitRoot(first,256)==15);
            assert(feeds.p.submitRoot(first+256,129)==14);
            assert(feeds.p.submitRoot(first+385,95)==31);
            assert(feeds.p.submitRoot(first+480,32)==30);
            if(f==1 || f==2)io.status=f==1?8:0x28;
            if(f==3)io.status=2;
            if(f>=4 && f<=6)io.bad=f;
            if(f==7)io.timeout=true;
            if(f==8)feeds.p.job[15].rootMask=0x8001;
            if(f==9)feeds.p.job[15].lba=61774592;
            if(f>=3){
                assert(!e.stream(io,feeds) && e.failed);
                if(f>=8)assert(!io.active);
                break;
            }
            assert(e.stream(io,feeds) && !io.active && !e.failed && !io.writes && !io.syncs);
            if(f){assert(feeds.retries==4 && !feeds.finished && feeds.p.rootUsed==1023);break;}
            assert(feeds.finished==4*(k+1) && !feeds.p.rootUsed && io.reads==feeds.finished);
        }
    }
    for(unsigned bad=0;bad<6;bad++){
        DataController io;
        CanoeMcq e;
        e.macDepth=32;e.extraMem=io.extra;e.extraBus=io.extension;
        assert(e.start(io) && e.rings==8);
        DataFeed feed;feed.p.clientSlots=32;
        assert(feed.p.submitRoot(first,256,C::clientBase+4096)==64);
        assert(feed.p.submitRoot(first,256,C::clientBase+55*C::unit*4096)==64);
        for(unsigned n=5;n<=256;n++){
            unsigned id=feed.p.submitRoot(first,n,C::clientBase);
            assert(id==(n>128?15:31) && !feed.p.rootUsed);
            auto &j=feed.p.job[id];
            if(bad==1)j.directPages--;
            if(bad==2)j.client=C::bus;
            if(bad==3)j.client+=4096;
            if(bad==4)j.lba=61774592;
            if(bad==5)j.rootMask=1;
            if(bad){
                assert(!e.stream(io,feed) && e.failed && !io.active && !io.reads);
                break;
            }
            assert(e.stream(io,feed) && !e.failed && io.reads==n-4 && !io.active &&
                   !io.writes && !io.syncs && !feed.p.rootUsed && feed.p.job[id].state==feed.p.Free);
        }
    }
    static unsigned char runs[4][C::stride],hash[C::maxPages*32];
    const unsigned char *src[4]={runs[0],runs[1],runs[2],runs[3]};
    for(unsigned n:{1,5,15,28,56,64,65,128,129,255,256}){
        for(unsigned bad=0;bad<=n;bad++){
            unsigned checked=0,copied=0;
            auto check=[&](const unsigned char *data,const unsigned char *dig){
                assert(data==runs[checked/64]+4096*(checked%64) && dig==hash+32*checked);
                return checked++!=bad;
            };
            auto copy=[&](unsigned off,const unsigned char *data,unsigned len){
                assert(checked==n && copied==off && data==runs[off/C::stride] && len<=C::stride);
                copied+=len;return true;
            };
            assert(deliverRoot(src,n,hash,check,copy)==(bad==n));
            assert(copied==(bad==n?4096*n:0));
        }
    }
    puts("HES 1 MiB root reads, disjoint pins, short PRD, CQ wrap/error, digest-before-copy and no writes OK");
}
'''
with tempfile.TemporaryDirectory(prefix='hes-canoe-root-') as d:
    exe=Path(d)/'mock'
    subprocess.run(['xcrun','clang++','-std=c++17','-O1','-Wall','-Wextra','-Werror',
        '-Wno-unused-function','-fno-exceptions','-fno-rtti','-I',here,'-DHES_ROOT_STAGE',
        '-DHES_BALDUR_DESKTOP','-fsanitize=address,undefined','-fno-sanitize-recover=all',
        '-o',exe,'-x','c++','-'],input=source,text=True,check=True)
    subprocess.run([exe],check=True)
    board=(here/'test-canoe-s1.cpp').read_text().split('int main()')[0]
    client=(here/'test-canoe-client.py').read_text().split("code=r'''")[1].split('struct {struct Engine')[0]
    client=client.replace('struct {unsigned load(', 'struct {unsigned stride=64;unsigned load(')
    impl=(here.parent/'display/canoe_client.inc').read_text()
    header=impl[impl.index('static unsigned hesClientStats'):impl.index('static void hesClientSync')]
    (Path(d)/'extracted-client.h').write_text(header+impl[impl.index('#ifdef HES_ROOT_STAGE'):])
    source='#include <cstring>\n#include <initializer_list>\n'+board+client+(here/'test-root-client.inc').read_text()
    subprocess.run(['xcrun','clang++','-std=c++17','-O1','-Wall','-Wextra','-Werror',
        '-Wno-unused-function','-fno-exceptions','-fno-rtti','-I',here,'-I',d,'-DHES_ROOT_STAGE',
        '-DHES_UFS_S1','-DHES_S1_PAIR_RELEASE','-DHES_S1_FOUR_READS',
        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
        '-o',exe,'-x','c++','-'],input=source,text=True,check=True)
    subprocess.run([exe],check=True)
