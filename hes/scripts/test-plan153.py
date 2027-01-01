"""Replay the actual SEC -> DarwinBoot D153 software reservation transfer."""
from pathlib import Path
from uuid import UUID
import subprocess
import sys

rev = int(sys.argv[1]) if len(sys.argv) == 2 else 153
assert rev in (153, 154, 155, 156, 157, 159, 164, 165, 166, 167, 168, 169, 170, 171, 172, 173, 174, 175, 176, 177, 178, 179, 180, 181, 182, 183, 184, 185, 186, 187, 188, 189, 190, 191, 192, 193, 194, 195, 196, 197, 198, 199, 200, 201, 202, 203, 204, 205, 206, 207, 208, 209, 210, 211, 212, 213, 214, 215, 216, 217, 218, 219, 220, 221, 222, 223, 224, 225, 226, 227, 228, 229, 230, 231, 232, 233, 234, 235, 236, 237, 238, 239, 240, 241, 242, 243)

base = Path("private/silicium")
board = base / "Platforms/Honor/hesPkg"
sec = (board / "Sec112/Sec.c").read_text()
darwin = (board / "DarwinBoot/DarwinBoot.c").read_text()
out = base / "Build/hesPkg/DEBUG_CLANGPDB"
guid = UUID("d1534a21-1eeb-44be-9733-b48a264c1750").bytes_le
assert guid in (out / "FV/SILICIUM_UEFI.fd").read_bytes()[:1048576]
efi = (out / "AARCH64/hesPkg/DarwinBoot/DarwinBoot/OUTPUT/DarwinBoot.efi").read_bytes()
assert guid in efi and b" plan153=%u" in efi

def block(src, anchor):
    assert src.count(anchor) == 1
    start = src.index(anchor)
    end = src.index("\n  }", start) + 4
    return src[start:end]

emit = block(sec, "  if (Release139[0] == 0x13908")
append = block(darwin, "  {\n    VOID *H = GetFirstGuidHob (&mPlan153Guid);")
assert sec.index("Cb136[1] = HesCb136") < sec.index(emit)
assert darwin.index(" rel139=%u") < darwin.index(append) < darwin.index("Status = gBS->ExitBootServices")
assert all(x not in emit + append for x in ("MmioWrite", "MmioRead", "gBS->"))
code = r'''
#include <stdio.h>
#include <stdint.h>
#include <assert.h>
#include <string.h>
#define UINT32 uint32_t
#define Stable156 0
#define Pre156 words
#define UINTN size_t
#define VOID void
#define CONST const
#define AsciiSPrint snprintf
#define AsciiStrStr strstr
#define AsciiStrLen strlen
#define GetFirstGuidHob(g) hob
#define GET_GUID_HOB_DATA_SIZE(h) bytes
#define GET_GUID_HOB_DATA(h) h
#define HesUsb135() now
#define BuildGuidDataHob(g,buf,n) do { assert((n)==sizeof(words)); memcpy(words,buf,n); ++published; } while(0)
static UINT32 words[4], published;
static void build(UINT32 *Release139,UINT32 *Usb135,UINT32 *Cb136){
''' + emit + r'''
}
struct Boot { char CommandLine[64]; };
static void transfer(struct Boot *Args,UINT32 *hob,size_t bytes,UINT32 mEntry135,UINT32 now){
''' + append + r'''
}
int main(void){
 const UINT32 off=0x4ffff;
 UINT32 p[]={0x13908,0x80303,off,0x80010,0x8ff10};
 for(unsigned i=0;i<5;++i){
    p[i]^=1; build(p,p+1,p+3); p[i]^=1;
    assert(!published);
 }
 build(p,p+1,p+3);
 assert(published==1);
 struct Boot b={"-v"};
 transfer(&b,NULL,16,off,off);
 transfer(&b,words,12,off,off);
 transfer(&b,words,20,off,off);
 transfer(&b,words,16,0x80303,off);
 transfer(&b,words,16,off,0x80303);
 for(unsigned i=0;i<4;++i){
    words[i]^=1; transfer(&b,words,16,off,off); words[i]^=1;
 }
 assert(!strcmp(b.CommandLine,"-v"));
 transfer(&b,words,16,off,off);
 transfer(&b,words,16,off,off);
 assert(!strcmp(b.CommandLine,"-v plan153=832"));
 puts(b.CommandLine);
 const size_t last=sizeof(b.CommandLine)-sizeof(" plan153=832");
 memset(b.CommandLine,'x',sizeof(b.CommandLine));
 b.CommandLine[last+1]=0;
 transfer(&b,words,16,off,off);
 assert(strlen(b.CommandLine)==last+1 && !strstr(b.CommandLine,"plan153"));
 b.CommandLine[last]=0;
 transfer(&b,words,16,off,off);
 assert(!strcmp(b.CommandLine+last," plan153=832"));
}
'''
exe = f"private/d{rev}-work/test-plan153"
subprocess.run(["clang","-std=c11","-Wall","-Wextra","-Werror","-fsanitize=address,undefined",
                "-x","c","-","-o",exe],input=code,text=True,check=True)
command_line = subprocess.check_output([exe],text=True).strip()
print("D153 SEC/DarwinBoot handoff, route changes, malformed HOB and command-line limits OK")

# Run the kernel probe and its actual row formatting in separate processes
# (the real entry runs only once). No PSCI, USB device access or device tools.
display = Path('hes/display')
probe = (display / f'reason{rev}.inc').read_text()
probe = "#define HES243_HOST 1\n#define HES242_HOST 1\n#define HES241_HOST 1\n#define HES240_HOST 1\n#define HES239_HOST 1\n#define HES238_HOST 1\n#define HES237_HOST 1\n#define HES236_HOST 1\n#define HES235_HOST 1\n#define HES234_HOST 1\n#define HES233_HOST 1\n#define HES232_HOST 1\n#define HES231_HOST 1\n#define HES230_HOST 1\n#define HES229_HOST 1\n#define HES228_HOST 1\n#define HES227_HOST 1\n#define HES226_HOST 1\n#define HES225_HOST 1\n#define HES224_HOST 1\n#define HES223_HOST 1\n#define HES222_HOST 1\n#define HES221_HOST 1\n#define HES220_HOST 1\n#define HES219_HOST 1\n#define HES218_HOST 1\n#define HES217_HOST 1\n#define HES216_HOST 1\n#define HES215_HOST 1\n#define HES214_HOST 1\n#define HES213_HOST 1\n#define HES212_HOST 1\n#define HES211_HOST 1\n#define HES210_HOST 1\n#define HES209_HOST 1\n#define HES208_HOST 1\n#define HES207_HOST 1\n#define HES206_HOST 1\n"+probe[probe.index(f'static void hesReason{rev}'):probe.index('    auto psci=')]
if rev==243:
    probe=probe.replace("unsigned services243=0;", "unsigned services243=0x61d6;").replace("unsigned driver243=0;", "unsigned driver243=0xe177;").replace("unsigned loads243=0;", "unsigned loads243=0xbc4;").replace("unsigned nubStage243=0;", "unsigned nubStage243=15;").replace("unsigned detail243=0;", "unsigned detail243=47;")
if rev==242:
    probe=probe.replace("unsigned services242=0;", "unsigned services242=0x61d6;").replace("unsigned driver242=0;", "unsigned driver242=0xe177;").replace("unsigned loads242=0;", "unsigned loads242=0xbc4;").replace("unsigned nubStage242=0;", "unsigned nubStage242=15;").replace("unsigned detail242=0;", "unsigned detail242=47;")
if rev==241:
    probe=probe.replace("unsigned services241=0;", "unsigned services241=0x61d6;").replace("unsigned driver241=0;", "unsigned driver241=0xe177;").replace("unsigned loads241=0;", "unsigned loads241=0xbc4;").replace("unsigned nubStage241=0;", "unsigned nubStage241=15;").replace("unsigned detail241=0;", "unsigned detail241=47;")
if rev==240:
    probe=probe.replace("unsigned services240=0;", "unsigned services240=0x61d6;").replace("unsigned driver240=0;", "unsigned driver240=0xe177;").replace("unsigned loads240=0;", "unsigned loads240=0xbc4;").replace("unsigned nubStage240=0;", "unsigned nubStage240=15;").replace("unsigned detail240=0;", "unsigned detail240=47;")
if rev==239:
    probe=probe.replace("unsigned services239=0;", "unsigned services239=0x61d6;").replace("unsigned driver239=0;", "unsigned driver239=0xe177;").replace("unsigned loads239=0;", "unsigned loads239=0xbc4;").replace("unsigned nubStage239=0;", "unsigned nubStage239=15;").replace("unsigned detail239=0;", "unsigned detail239=47;")
if rev==238:
    probe=probe.replace("unsigned services238=0;", "unsigned services238=0x61d6;").replace("unsigned driver238=0;", "unsigned driver238=0xe177;").replace("unsigned loads238=0;", "unsigned loads238=0xbc4;").replace("unsigned nubStage238=0;", "unsigned nubStage238=15;").replace("unsigned detail238=0;", "unsigned detail238=47;")
if rev==237:
    probe=probe.replace("unsigned services237=0;", "unsigned services237=0x61d6;").replace("unsigned driver237=0;", "unsigned driver237=0xe177;").replace("unsigned loads237=0;", "unsigned loads237=0xbc4;").replace("unsigned nubStage237=0;", "unsigned nubStage237=15;").replace("unsigned detail237=0;", "unsigned detail237=47;")
if rev==236:
    probe=probe.replace("unsigned services236=0;", "unsigned services236=0x61d6;").replace("unsigned driver236=0;", "unsigned driver236=0xe177;").replace("unsigned loads236=0;", "unsigned loads236=0xbc4;").replace("unsigned nubStage236=0;", "unsigned nubStage236=15;").replace("unsigned detail236=0;", "unsigned detail236=47;")
if rev==235:
    probe=probe.replace("unsigned services235=0;", "unsigned services235=0x61d6;").replace("unsigned driver235=0;", "unsigned driver235=0xe177;").replace("unsigned loads235=0;", "unsigned loads235=0xbc4;").replace("unsigned nubStage235=0;", "unsigned nubStage235=15;").replace("unsigned detail235=0;", "unsigned detail235=47;")
if rev==234:
    probe=probe.replace("unsigned services234=0;", "unsigned services234=0x61d6;").replace("unsigned driver234=0;", "unsigned driver234=0xe177;").replace("unsigned loads234=0;", "unsigned loads234=0xbc4;").replace("unsigned nubStage234=0;", "unsigned nubStage234=15;").replace("unsigned detail234=0;", "unsigned detail234=47;")
if rev==233:
    probe=probe.replace("unsigned services233=0;", "unsigned services233=0x61d6;").replace("unsigned driver233=0;", "unsigned driver233=0xe177;").replace("unsigned loads233=0;", "unsigned loads233=0xbc4;").replace("unsigned nubStage233=0;", "unsigned nubStage233=15;").replace("unsigned detail233=0;", "unsigned detail233=47;")
if rev==232:
    probe=probe.replace("unsigned services232=0;", "unsigned services232=0x61d6;").replace("unsigned driver232=0;", "unsigned driver232=0xe177;").replace("unsigned loads232=0;", "unsigned loads232=0xbc4;").replace("unsigned nubStage232=0;", "unsigned nubStage232=15;").replace("unsigned detail232=0;", "unsigned detail232=47;")
if rev==231:
    probe=probe.replace("unsigned services231=0;", "unsigned services231=0x61d6;").replace("unsigned driver231=0;", "unsigned driver231=0xe177;").replace("unsigned loads231=0;", "unsigned loads231=0xbc4;").replace("unsigned nubStage231=0;", "unsigned nubStage231=15;").replace("unsigned detail231=0;", "unsigned detail231=47;")
if rev==230:
    probe=probe.replace("unsigned services230=0;", "unsigned services230=0x61d6;").replace("unsigned driver230=0;", "unsigned driver230=0xe177;").replace("unsigned loads230=0;", "unsigned loads230=0xbc4;").replace("unsigned nubStage230=0;", "unsigned nubStage230=15;").replace("unsigned detail230=0;", "unsigned detail230=47;")
if rev==229:
    probe=probe.replace("unsigned services229=0;", "unsigned services229=0x61d6;").replace("unsigned driver229=0;", "unsigned driver229=0xe177;").replace("unsigned loads229=0;", "unsigned loads229=0xbc4;").replace("unsigned nubStage229=0;", "unsigned nubStage229=15;").replace("unsigned detail229=0;", "unsigned detail229=47;")
if rev==228:
    probe=probe.replace("unsigned services228=0;", "unsigned services228=0x61d6;").replace("unsigned driver228=0;", "unsigned driver228=0xe177;").replace("unsigned loads228=0;", "unsigned loads228=0xbc4;").replace("unsigned nubStage228=0;", "unsigned nubStage228=15;").replace("unsigned detail228=0;", "unsigned detail228=47;")
if rev==227:
    probe=probe.replace("unsigned services227=0;", "unsigned services227=0x61d6;").replace("unsigned driver227=0;", "unsigned driver227=0xe177;").replace("unsigned loads227=0;", "unsigned loads227=0xbc4;").replace("unsigned nubStage227=0;", "unsigned nubStage227=15;").replace("unsigned detail227=0;", "unsigned detail227=47;")
if rev==226:
    probe=probe.replace("unsigned services226=0;", "unsigned services226=0x61d6;").replace("unsigned driver226=0;", "unsigned driver226=0xe177;").replace("unsigned loads226=0;", "unsigned loads226=0xbc4;").replace("unsigned nubStage226=0;", "unsigned nubStage226=15;").replace("unsigned detail226=0;", "unsigned detail226=47;")
if rev==225:
    probe=probe.replace("unsigned services225=0;", "unsigned services225=0x61d6;").replace("unsigned driver225=0;", "unsigned driver225=0xe177;").replace("unsigned loads225=0;", "unsigned loads225=0xbc4;").replace("unsigned nubStage225=0;", "unsigned nubStage225=15;").replace("unsigned detail225=0;", "unsigned detail225=47;")
if rev==224:
    probe=probe.replace("unsigned services224=0;", "unsigned services224=0x61d6;").replace("unsigned driver224=0;", "unsigned driver224=0xe177;").replace("unsigned loads224=0;", "unsigned loads224=0xbc4;").replace("unsigned nubStage224=0;", "unsigned nubStage224=15;").replace("unsigned detail224=0;", "unsigned detail224=47;")
if rev==223:
    probe=probe.replace("unsigned services223=0;", "unsigned services223=0x61d6;").replace("unsigned driver223=0;", "unsigned driver223=0xe177;").replace("unsigned loads223=0;", "unsigned loads223=0xbc4;").replace("unsigned nubStage223=0;", "unsigned nubStage223=15;").replace("unsigned detail223=0;", "unsigned detail223=47;")
if rev==222:
    probe=probe.replace("unsigned services222=0;", "unsigned services222=0x61d6;").replace("unsigned driver222=0;", "unsigned driver222=0xe177;").replace("unsigned loads222=0;", "unsigned loads222=0xbc4;").replace("unsigned nubStage222=0;", "unsigned nubStage222=15;").replace("unsigned detail222=0;", "unsigned detail222=47;")
if rev==221:
    probe=probe.replace("unsigned services221=0;", "unsigned services221=0x61d6;").replace("unsigned driver221=0;", "unsigned driver221=0xe177;").replace("unsigned loads221=0;", "unsigned loads221=0xbc4;").replace("unsigned nubStage221=0;", "unsigned nubStage221=15;").replace("unsigned detail221=0;", "unsigned detail221=47;")
if rev==220:
    probe=probe.replace("unsigned services220=0;", "unsigned services220=0x61d6;").replace("unsigned driver220=0;", "unsigned driver220=0xe177;").replace("unsigned loads220=0;", "unsigned loads220=0xbc4;").replace("unsigned nubStage220=0;", "unsigned nubStage220=15;").replace("unsigned detail220=0;", "unsigned detail220=47;")
if rev==219:
    probe=probe.replace("unsigned services219=0;", "unsigned services219=0x61d6;").replace("unsigned driver219=0;", "unsigned driver219=0xe177;").replace("unsigned loads219=0;", "unsigned loads219=0xbc4;").replace("unsigned nubStage219=0;", "unsigned nubStage219=15;").replace("unsigned detail219=0;", "unsigned detail219=47;")
if rev==218:
    probe=probe.replace("unsigned services218=0;", "unsigned services218=0x61d6;").replace("unsigned driver218=0;", "unsigned driver218=0xe177;").replace("unsigned loads218=0;", "unsigned loads218=0xbc4;").replace("unsigned nubStage218=0;", "unsigned nubStage218=15;").replace("unsigned detail218=0;", "unsigned detail218=47;")
if rev==217:
    probe=probe.replace("unsigned services217=0;", "unsigned services217=0x61d6;").replace("unsigned driver217=0;", "unsigned driver217=0xe177;").replace("unsigned loads217=0;", "unsigned loads217=0xbc4;").replace("unsigned nubStage217=0;", "unsigned nubStage217=15;").replace("unsigned detail217=0;", "unsigned detail217=47;")
if rev==216:
    probe=probe.replace("unsigned services216=0;", "unsigned services216=0x61d6;").replace("unsigned driver216=0;", "unsigned driver216=0xe177;").replace("unsigned loads216=0;", "unsigned loads216=0xbc4;").replace("unsigned nubStage216=0;", "unsigned nubStage216=15;").replace("unsigned detail216=0;", "unsigned detail216=47;")
if rev==215:
    probe=probe.replace("unsigned services215=0;", "unsigned services215=0x61d6;").replace("unsigned driver215=0;", "unsigned driver215=0xe177;").replace("unsigned loads215=0;", "unsigned loads215=0xbc4;").replace("unsigned nubStage215=0;", "unsigned nubStage215=15;").replace("unsigned detail215=0;", "unsigned detail215=24;")
if rev==214:
    probe=probe.replace("unsigned services214=0;", "unsigned services214=0x60c2;").replace("unsigned driver214=0;", "unsigned driver214=0xe173;").replace("unsigned loads214=0;", "unsigned loads214=0xbc4;").replace("unsigned nubStage214=0;", "unsigned nubStage214=8;").replace("unsigned detail214=0;", "unsigned detail214=24;")
if rev==213:
    probe=probe.replace("unsigned services213=0;", "unsigned services213=0x60c2;").replace("unsigned driver213=0;", "unsigned driver213=0xe173;").replace("unsigned loads213=0;", "unsigned loads213=0xbc4;").replace("unsigned nubStage213=0;", "unsigned nubStage213=8;").replace("unsigned detail213=0;", "unsigned detail213=27;")
if rev==212:
    probe=probe.replace("unsigned services212=0;", "unsigned services212=0x60c2;").replace("unsigned driver212=0;", "unsigned driver212=0xe173;").replace("unsigned loads212=0;", "unsigned loads212=0xbc4;").replace("unsigned nubStage212=0;", "unsigned nubStage212=8;")
if rev==211:
    probe=probe.replace("unsigned services211=0;", "unsigned services211=0x60c0;").replace("unsigned driver211=0;", "unsigned driver211=0xe071;").replace("unsigned loads211=0;", "unsigned loads211=0xbc4;")
if rev==210:
    probe=probe.replace("unsigned services210=0;", "unsigned services210=0x60c0;").replace("unsigned driver210=0;", "unsigned driver210=0xe071;")
if rev==209:
    probe=probe.replace("unsigned services209=0;", "unsigned services209=0x60c0;").replace("unsigned driver209=0;", "unsigned driver209=0xe041;")
if rev==208:
    probe=probe.replace("unsigned services208=0;", "unsigned services208=0x60c0;")
mock = (display / 'test-usb151.cpp').read_text().split('int main()',1)[0]
test = mock + r'''
#include "../ufs/start152.h"
#include "card.h"
#define hesRow originalRow
#include "row.h"
#undef hesRow
#if REV>=154
#include "report154.h"
#include "../usb/event154.h"
#include "../usb/audit157.h"
#if REV>=192
#include "../usb/trial192.h"
#elif REV>=189
#include "../usb/trial189.h"
#elif REV==188
#include "../usb/trial188.h"
#elif REV==187
#include "../usb/trial187.h"
#elif REV>=164
#include "../usb/trial164.h"
#endif
#if REV>=164
#include "../usb/preflight172.h"
#include "../usb/reset173.h"
#include "../usb/reset174.h"
#include "../usb/reset175.h"
#include "../usb/reset176.h"
#include "../usb/reset177.h"
#include "../usb/reset178.h"
#include "../ufs/occupancy179.h"
#endif
#endif
static unsigned mode, plan, allocations, rows[5][2];
alignas(4096) static unsigned gcc[1024], aux[1024], dev[1024], gr0[1024], gr1[1024], bank3[1024];
namespace hesufs {
extern "C" void *hesAlloc(size_t n,size_t align) {
    assert(align==4096);
    if(++allocations==3){
        if(mode==4) return nullptr;
        if(mode==5) bank3[0]|=1;
    }
    return Mock151::alloc(n);
}
extern "C" void hesFree(void *p,size_t n){Mock151::release(static_cast<uint8_t*>(p),n);}
extern "C" uintptr_t hesPhys(uintptr_t v){return Mock151::translate(reinterpret_cast<uint8_t*>(v));}
}
static unsigned *ml_io_map(unsigned pa,unsigned n){
    assert(n==4096);
    switch(pa){
      case 0x139000:return gcc;
      case 0x150000:return aux;
      case 0xa60c000:return dev;
      case 0xa6f8000:{static unsigned wrapper[1024];wrapper[0x808/4]=REV>=196?0:9;wrapper[0x810/4]=REV>=196?1u<<28:0;return wrapper;}
      case 0x15000000:return gr0;
      case 0x15001000:return gr1;
      case 0x15080000:case 0x15082000:{
        alignas(4096) static unsigned retained[2][1024];
        auto p=retained[pa==0x15082000];
        p[0]=mode==15?2:1;p[8]=mode==15?0:4096;
        return p;
      }
      case 0x15083000:return bank3;
      default:assert(false); return nullptr;
    }
}
static void IOSleep(unsigned ms){
    if(ms==20 && mode>=14 && mode<=15 && dev[449]==(REV>=176 && mode==15?0x40f00000u:0x40000000u)){dev[449]&=~0x40000000u;dev[515]=0;if(mode==14)dev[256]=0;}
    if(ms==1){gcc[1]=0xfa22f800;gcc[6]=0x08000001;}
}
static bool PE_parse_boot_argn(const char *key,unsigned *v,unsigned size){
    assert(size==4);
    if(!strncmp(key,"pre156",6)){const unsigned pre[]={0x1f000,1,0xe0,0x60,0,0};*v=REV>=157?pre[key[6]-'a']:unsigned(key[6]-'a'+1);return mode!=7;}
    if(!strcmp(key,"mod183")){*v=REV>=184 && mode==15?0x54849849:mode==24?0x5484d84d:0x54043043;return mode!=25;}
    if(!strcmp(key,"ret183")){*v=(REV>=184 && mode==15) || mode==24?0x52001001:0x52000000;return mode!=25;}
    if(!strcmp(key,"ret182")){*v=(REV>=184 && mode==15) || mode==24?0x52001001:0x52000000;return mode!=25;}
    if(!strcmp(key,"ret181")){*v=mode==24?0x1810400:0x1810000;return mode!=25;}
    if(!strcmp(key,"t169")){*v=mode==10?0x38091:0x38071;return mode!=8 && mode!=9;}
    if(!strcmp(key,"cb159")){*v=mode==8?0x206:REV>=165?(mode==10?(REV>=169?0x10280:0x6280):REV>=171?(mode==11?0x43280:mode==12?0x53280:0xc8280):REV==170?0xb8280:REV>=168?0xa8280:REV==167?0x98280:0x88280):0x280;return mode!=9;}
    if(!strcmp(key,"plan153")){*v=plan;return mode!=1;}
    if(!strcmp(key,"rel139"))*v=0x13908;
    else if(!strcmp(key,"usb135a"))*v=0x80303;
    else if(!strcmp(key,"usb135b") || !strcmp(key,"usb135c"))*v=0x4ffff;
    else if(!strcmp(key,"usb135d"))*v=mode==2?0x80303:0x4ffff;
    else if(!strcmp(key,"cb136a"))*v=0x80010;
    else {assert(!strcmp(key,"cb136b"));*v=0x8ff10;}
    return true;
}
static const unsigned hes_frame_state=8, hes_frame_count=24;
struct Reason146{unsigned remaining=15;};
static void hesRow(volatile unsigned *p,unsigned y,char c,unsigned a,unsigned b){
    assert('A'<=c && c<='E');rows[c-'A'][0]=a;rows[c-'A'][1]=b;
    originalRow(p,y,c,a,b);
}
#define IOLog(...) printf(__VA_ARGS__)
''' + probe + r'''
    show(0);
}
int main(int argc,char **argv){
    assert(argc==3 && sscanf(argv[1],"-v plan153=%u",&plan)==1);
    mode=unsigned(atoi(argv[2]));
    gcc[1]=0x0222f801;aux[6]=0xfa222800;gcc[6]=0x88000001;gcc[36]=gcc[37]=0x08000001;
    if(REV>=196)dev[448]=5;
    dev[72]=0x33313130;dev[80]=0x4020400a;dev[451]=0x420004;dev[68]=0x102004;
    gr0[8]=0x4c017e74;gr0[9]=0x60000051;gr0[10]=0x5211;gr0[0]=0x002d0406;
    gr0[512]=0x80000060;gr0[513]=0x80000042;gr0[769]=REV>=180 && mode!=23?2:5;
    gr0[515]=0x40;gr0[771]=0x20003;bank3[0]=0xe0;bank3[22]=0x400;gr1[3]=0x100ff;
    if(mode>=14){dev[515]=0x406;dev[256]=0x12340000;}
    if(mode>=17){dev[515]=0;dev[257]=1;if(mode==18)dev[258]=64;if(mode==19)dev[450]=1;}
    if(mode==20 || mode==22)dev[449]=0x100;
    if(mode==21 || mode==22)dev[451]=0x420005;
    if(REV>=176 && (mode==15 || mode==17))dev[449]=0x00f00000;
    if(mode==13){dev[0x80c/4]=dev[0x81c/4]=0x400;dev[0x700/4]=8;dev[0x708/4]=1;}
    if(mode==3)dev[258]=4096;
    unsigned before[4][1024];
    static uint32_t screen[panelW*panelH];
    paintPanel(screen,24);
    statusCard(screen+panelW*100,8,24);
    unsigned* observed[]={gr0,gr1,bank3,dev};
    for(unsigned i=0;i<4;i++)memcpy(before[i],observed[i],4096);
#if REV>=154
#if REV>=155
    dev[81]=0x1234;dev[83]=0x5678;
    if(mode==6)gr1[515]=~0u;
#if REV>=157
    if(mode!=6)gr1[515]=1;
    bank3[4]=0x60;dev[81]=0x01092486;dev[83]=0x90420086;
    before[1][515]=gr1[515];before[2][4]=bank3[4];
#if REV==243
    hesReason243(screen);
#elif REV==242
    hesReason242(screen);
#elif REV==241
    hesReason241(screen);
#elif REV==240
    hesReason240(screen);
#elif REV==239
    hesReason239(screen);
#elif REV==238
    hesReason238(screen);
#elif REV==237
    hesReason237(screen);
#elif REV==236
    hesReason236(screen);
#elif REV==235
    hesReason235(screen);
#elif REV==234
    hesReason234(screen);
#elif REV==233
    hesReason233(screen);
#elif REV==232
    hesReason232(screen);
#elif REV==231
    hesReason231(screen);
#elif REV==230
    hesReason230(screen);
#elif REV==229
    hesReason229(screen);
#elif REV==228
    hesReason228(screen);
#elif REV==227
    hesReason227(screen);
#elif REV==226
    hesReason226(screen);
#elif REV==225
    hesReason225(screen);
#elif REV==224
    hesReason224(screen);
#elif REV==223
    hesReason223(screen);
#elif REV==222
    hesReason222(screen);
#elif REV==221
    hesReason221(screen);
#elif REV==220
    hesReason220(screen);
#elif REV==219
    hesReason219(screen);
#elif REV==218
    hesReason218(screen);
#elif REV==217
    hesReason217(screen);
#elif REV==216
    hesReason216(screen);
#elif REV==215
    hesReason215(screen);
#elif REV==214
    hesReason214(screen);
#elif REV==213
    hesReason213(screen);
#elif REV==212
    hesReason212(screen);
#elif REV==211
    hesReason211(screen);
#elif REV==210
    hesReason210(screen);
#elif REV==209
    hesReason209(screen);
#elif REV==208
    hesReason208(screen);
#elif REV==207
    hesReason207(screen);
#elif REV==206
    hesReason206(screen);
#elif REV==205
    hesReason205(screen);
#elif REV==204
    hesReason204(screen);
#elif REV==203
    hesReason203(screen);
#elif REV==202
    hesReason202(screen);
#elif REV==201
    hesReason201(screen);
#elif REV==200
    hesReason200(screen);
#elif REV==199
    hesReason199(screen);
#elif REV==198
    hesReason198(screen);
#elif REV==197
    hesReason197(screen);
#elif REV==196
    hesReason196(screen);
#elif REV==195
    hesReason195(screen);
#elif REV==194
    hesReason194(screen);
#elif REV==193
    hesReason193(screen);
#elif REV==192
    hesReason192(screen);
#elif REV==191
    hesReason191(screen);
#elif REV==190
    hesReason190(screen);
#elif REV==189
    hesReason189(screen);
#elif REV==188
    hesReason188(screen);
#elif REV==187
    hesReason187(screen);
#elif REV==186
    hesReason186(screen);
#elif REV==185
    hesReason185(screen);
#elif REV==184
    hesReason184(screen);
#elif REV==183
    hesReason183(screen);
#elif REV==182
    hesReason182(screen);
#elif REV==181
    hesReason181(screen);
#elif REV==180
    hesReason180(screen);
#elif REV==179
    hesReason179(screen);
#elif REV==178
    hesReason178(screen);
#elif REV==177
    hesReason177(screen);
#elif REV==176
    hesReason176(screen);
#elif REV==175
    hesReason175(screen);
#elif REV==174
    hesReason174(screen);
#elif REV==173
    hesReason173(screen);
#elif REV==172
    hesReason172(screen);
#elif REV==171
    hesReason171(screen);
#elif REV==170
    hesReason170(screen);
#elif REV==169
    hesReason169(screen);
#elif REV==168
    hesReason168(screen);
#elif REV==167
    hesReason167(screen);
#elif REV==166
    hesReason166(screen);
#elif REV==165
    hesReason165(screen);
#elif REV==164
    hesReason164(screen);
#elif REV==159
    hesReason159(screen);
#else
    hesReason157(screen);
#endif
#elif REV==156
    hesReason156(screen);
#else
    hesReason155(screen);
#endif
    if(mode==6)before[1][515]=~0u;
    before[3][81]=REV>=157?0x01092486:0x1234;before[3][83]=REV>=157?0x90420086:0x5678;
#else
    hesReason154(screen);
#endif
    char path[96];
    snprintf(path,sizeof(path),"private/d%d-work/replay-%u.pgm",REV,mode);
    auto frame=fopen(path,"wb");assert(frame);
    fprintf(frame,"P5\n%u %u\n255\n",panelW,panelH);
    uint8_t row[panelW];
    for(unsigned y=0;y<panelH;y++){
        for(unsigned x=0;x<panelW;x++)row[x]=uint8_t(screen[y*panelW+x]>>8);
        assert(fwrite(row,1,panelW,frame)==panelW);
    }
    assert(!fclose(frame));
#else
    hesReason153(screen);
#endif
    if(mode==14 || mode==15)before[3][515]=0;
    if(REV>=174 && (mode==15 || mode==17))before[3][256]=before[3][257]=0;
    if(mode==14)before[3][256]=0;
    if(mode==16)before[3][449]=0x40000000;
    if(mode==5)before[2][0]|=1;
    for(unsigned i=0;i<4;i++)assert(!memcmp(before[i],observed[i],4096));
    const unsigned stages[]={REV>=172?0xfbu:REV==171?0xfau:REV==170?0xf9u:REV>=168?0xe9u:REV==167?0xd9u:REV>=165?0xc9u:REV==164?0xb9u:REV==159?0xa9u:REV>=157?0x97u:REV==156?0x87u:REV==155?0x77u:REV==154?0x67u:0x57u,0x50,0x49,0x39,0x56,0x45,0x56,0x81,0xa1,0xa1,0xc1,0xc1,0xc1,0xf1,0xfc,REV>=174?0xfdu:0xf2u,0xf3,0xfd,0x39,0xf1,0xf3,0xf3,0xf3,0xed,0xeb,0xeb},progress[]={5,1,0,0,5,3};
    assert(mode<26 && rows[0][0]==((REV>=177 && (mode==0 || mode==14 || mode==15 || mode==17))?(REV>=181?0xeau:REV==180?0xecu:REV==179?0xeeu:REV==178?0xefu:0xfeu):stages[mode]) && !Mock151::live);
#if REV>=155
    (void)progress;
#if REV>=157
    if(!mode && REV>=179)assert(rows[1][0]==(REV>=204?0xf87fc817u:REV==203?0xf87fd105u:REV==202?0x87fd105u:REV==201?0x7fd105u:REV>=180?5u:33u) && rows[1][1]==(REV==243?0xd195407fu:REV==242?0xd095407fu:REV==241?0xcf95407fu:REV==240?0xce95407fu:REV==239?0xcd95407fu:REV==238?0xcc95407fu:REV==237?0xcb95407fu:REV==236?0xca95407fu:REV==235?0xc995407fu:REV==234?0xc895407fu:REV==233?0xc795407fu:REV==232?0xc695407fu:REV==231?0xc595407fu:REV==230?0xc495407fu:REV==229?0xc395407fu:REV==228?0xc295407fu:REV==227?0xc195407fu:REV==226?0xc095407fu:REV==225?0xbf95407fu:REV==224?0xbe95407fu:REV==223?0xbd95407fu:REV==222?0xbc95407fu:REV==221?0xbb95407fu:REV==220?0xba95407fu:REV==219?0xb995407fu:REV==218?0xb895407fu:REV==217?0xb795407fu:REV==216?0xb695407fu:REV==215?0xb595407fu:REV==214?0xb495407fu:REV==213?0xb395407fu:REV==212?0xb295407fu:REV==211?0xb195407fu:REV==210?0xb095407fu:REV==209?0xa995407fu:REV==208?0xa895407fu:REV==207?0xa795407fu:REV==206?0xa695407fu:REV==205?0xa595407fu:REV==204?0xa495407fu:REV==203?0xa395407fu:REV==202?0xa295407fu:REV==201?0xa195407fu:REV==200?0xa095407fu:REV==199?0x9995407fu:REV==198?0x9895407fu:REV==197?0x9795407fu:REV==196?0x9695407fu:REV==195?0x9580467fu:REV==194?0x9401467fu:REV==193?0x9301007fu:REV==192?0x9201007fu:REV==191?0x9100007fu:0u) && rows[2][0]==(REV>=202?0x61111u:REV==201?0x61111u:REV==200?0x61111u:REV==199?0x61111u:REV==198?0x61111u:REV==197?0x60011u:REV==196?0x60001u:0x60000u) && rows[2][1]==(REV>=215?0x61d60202u:REV>=212?0x60c20202u:REV>=208?0x60c00202u:REV>=206?0x202u:REV>=204?0x403f0202u:0x202u));
    if(!mode && REV<179)assert(rows[0][1]==0x80007 && rows[1][0]==3 && rows[1][1]==6144 && !rows[2][1] && rows[3][0]==(REV>=169?0x38071u:0u));
#else
    if(!mode)assert(rows[0][1]==0x80007 && rows[3][0]==(REV==156?5u:0x1234u) && rows[3][1]==(REV==156?6u:0x5678u) && rows[4][0]==0x40400);
#endif
    if(mode==6)assert(rows[4][0]==0x10400);
#else
    assert(rows[2][0]==(mode==1?~0u:0x340u) && rows[2][1]==progress[mode]);
    if(!mode){
        assert(rows[0][1]==(REV==154?0x80007:0x80005) && rows[1][0]==2 && !rows[1][1]);
        assert(rows[3][0]==0x100ff && rows[3][1]==0xe0 && rows[4][0]==0x400);
    }
#endif
    printf("D%d replay %u A %08X %08X C %08X %08X\n",REV,mode,rows[0][0],rows[0][1],rows[2][0],rows[2][1]);
}
'''
host = exe + '-host'
subprocess.run(['xcrun','clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                f'-DREV={rev}','-I',str(display),'-x','c++','-','-o',host],input=test,text=True,check=True)
for mode in range(26 if rev>=181 else 24 if rev==180 else 23 if rev>=175 else 20 if rev==174 else 17 if rev==173 else 14 if rev==172 else 13 if rev==171 else 11 if rev>=165 else 10 if rev>=159 else 8 if rev>=156 else 7 if rev==155 else 6):
    subprocess.run([host,command_line,str(mode)],check=True)
