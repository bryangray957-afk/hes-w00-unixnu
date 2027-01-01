"""Exercise the staged HES A840 implementation on the host, including register safety."""
from pathlib import Path
from xml.etree import ElementTree as ET
from concurrent.futures import ThreadPoolExecutor
import os
import re
import subprocess
import tempfile
import argparse
import hes_metal
import hes_baldur
import hes_metal_tiles

if not __debug__:
    raise RuntimeError('Run with assertions enabled')
os.chdir(hes_baldur.ROOT)
tmp=tempfile.TemporaryDirectory(prefix='hes-gmem-')
G=Path(tmp.name)
args=argparse.ArgumentParser()
args.add_argument('--tile-bounds',action='store_true')
args.add_argument('--ui-passes',action='store_true')
args.add_argument('--slice-fence',action='store_true')
args.add_argument('--pass-chain',action='store_true')
args.add_argument('--wide-passes',action='store_true')
args.add_argument('--turnip-passes',action='store_true')
args.add_argument('--pass-cost',action='store_true')
args.add_argument('--tile-order',action='store_true')
args.add_argument('--fetch-runs',action='store_true')
args.add_argument('--ordered-prefix',action='store_true')
args.add_argument('--display-lists',action='store_true')
options=args.parse_args()
options.ordered_prefix |= options.display_lists
options.fetch_runs |= options.ordered_prefix
options.tile_order |= options.fetch_runs
options.pass_cost |= options.tile_order
options.turnip_passes |= options.pass_cost
options.wide_passes |= options.turnip_passes
options.pass_chain |= options.wide_passes
options.slice_fence |= options.pass_chain
ui=options.ui_passes or options.slice_fence
tiles=options.tile_bounds or ui
N=hes_metal.stage(G, baldur=True, gmem=True, desktop=ui, packets=ui)
P=N/'cpp/pm4-a740'
orig=(P/'tests/pm4_a740_test.cpp').read_text()
if tiles:
    hes_metal_tiles.adapt(N)
if ui:
    hes_metal_tiles.ui_passes(N)
if options.slice_fence:
    hes_metal_tiles.slice_fence(N)
if options.pass_chain:
    hes_metal_tiles.pass_chain(N)
if options.wide_passes:
    hes_metal_tiles.wide_passes(N)
if options.turnip_passes:
    hes_metal_tiles.turnip_passes(N)
if options.pass_cost:
    hes_metal_tiles.pass_cost(N)
if options.tile_order:
    hes_metal_tiles.tile_order(N)
if options.fetch_runs:
    import hes_metal_runs
    hes_metal_runs.adapt(N)
    if options.ordered_prefix:
        hes_metal_runs.ordered_prefix(N)
if options.display_lists:
    import hes_metal_desktop
    hes_metal_desktop.display_lists(N)
H=Path('iceland/package/adreno840/IcelandA840HwInit.h')
def allowed():
    # Decode the variant filter from HES's Mesa schema. Use the actual
    # write-protection ranges programmed by IcelandA840HwInit.h.
    regs=set()
    doc=ET.parse(P/'third_party/mesa-registers/xml/adreno/a6xx.xml')
    root=next(i for i in doc.getroot() if i.tag.endswith('}domain') and i.get('name')=='A6XX')
    def visit(node,base):
        for child in node:
            tag=child.tag.split('}')[-1]
            if tag not in {'array','reg32','reg64','stripe'}: continue
            v=child.get('variants')
            if v in ('A6XX','A7XX','A6XX-A7XX'):continue
            if v not in (None,'A8XX','A8XX-','A7XX-'): raise ValueError(v)
            offset=base+int(child.get('offset','0'),0)
            for i in range(int(child.get('length','1'),0)):
                index=offset+i*int(child.get('stride','1'),0)
                if tag.startswith('reg') or (tag=='array' and not any(x.tag.split('}')[-1].startswith('reg') for x in child)):
                    regs.add(index)
                    if tag=='reg64':regs.add(index+1)
                else:
                    visit(child,index)
    visit(root,0)
    protect=H.read_text().split('IcelandA840Protect[] = {',1)[1].split('};')[0]
    values=[int(x,16) for x in re.findall(r'0x[0-9a-fA-F]+',protect)]
    assert len(values)>36 and 0x8230 in regs and 0x88e5 in regs and 0x8937 in regs
    ranges=[(x&0x3ffff,(x&0x3ffff)+((x>>18)&0x1fff)) for x in values if x]
    assert any(a<=0x8e07<=b for a,b in ranges)
    return 'static constexpr uint32_t kA8xxAllowedRegs[] = {' + ','.join(map(str,sorted(regs))) + '''};
static constexpr size_t kA8xxAllowedRegCount = std::size(kA8xxAllowedRegs);
static bool is_protected(uint32_t reg) {
    constexpr uint32_t spans[][2]={''' + ','.join('{%d,%d}'%r for r in ranges)+'''};
    for(const auto &span : spans) if(reg>=span[0] && reg<=span[1]) return true;
    return false;
}
'''
def cut(s,a,b):
    i=s.index(a)
    j=s.index(b,i+len(a))
    return s[:i]+s[j:]
# Port the four M7 oracles to HES's per-generation build. Gen7 is absent
# from the release. Verify the actual Gen8 descriptor and resolve packets
# instead of relying on the donor's schema-only address helpers.
donor=hes_baldur.donor('a840-gmem-18mib').split('+// ---------- OPD2511 M7: A840 18 MiB GMEM tiling enablement ----------',1)[1].split('\n int main(int argc, char **argv)',1)[0]
t='\n'.join(i[1:] for i in donor.splitlines() if i.startswith('+'))+'\n'
t=hes_baldur.replace(t,'nm::pm4::a8xx_reg_cp_protected(reg)','is_protected(reg)',2)
t=hes_baldur.replace(t,'w.is_a8xx() && w.has_ubwc_coherency_quirk()', 'w.chip_id() == NM_ADRENO840_CHIP_ID && w.needs_ubwc_cache_clean()')
t=cut(t,'    assert(nm_gmem_base_for_chip','    auto set_color')
t=cut(t,'    // A740 128x128','    // 3. 4x RGBA16F')
t=cut(t,'        NmA740GmemTilePlan p740{};','\n    }')
t=cut(t,'    // A740 regression: gen7','\n}')
t=hes_baldur.replace(t,'nm_a740_pack_texture_descriptor_ex_for_chip(NM_ADRENO840_CHIP_ID, &tp, nullptr, 0.0f, raw)','nm_a740_pack_texture_descriptor(&tp, raw)')
t=hes_baldur.replace(t,'    assert(batch.segments.size() == 1u);','    assert(batch.segments.size() == 1u);\n    hes_budget(bytes, as_gen, lim);')
t='''static void hes_budget(const std::vector<uint8_t>&, uint64_t, nm::pm4::IbLimits);
'''+t
preamble='''#define NM_PM4_GEN 8
#define nm nm_g8
#include "pm4_a740/pm4_gen_symbols.h"
#include <algorithm>
'''+orig[:orig.index('void test_standalone_scanout()')]+'''
}
#include "a8xx_enums.xml.h"
#include "a8xx_descriptors.xml.h"
#include "pm4_a740/pm4_chip_select.h"
'''
main='''
#include "gmem-a840.inc"
int main(){
 setvbuf(stdout,nullptr,_IONBF,0);
 assert(nm_pm4_select_chip(NM_ADRENO840_CHIP_ID)==0);
 test_m7_a840_gmem_18mib_planner();
 test_m7_a840_gmem_pass_registers();
 test_m7_a840_gmem_a2d_raw_src_va();
 test_m7_a840_gmem_fb_fetch_descriptors();
 hes_geometry_and_switches();
}
'''
if options.display_lists:
    preamble+='\n#define HES_TEST_DISPLAY_LISTS 1\nextern "C" void hes_a840_lists_take(uint16_t *);\n'
    preamble+='extern "C" unsigned hes_packet_hits(unsigned);\nextern "C" unsigned hes_preamble_hits();\n'
    preamble+='extern "C" void hes_a840_pairs_take(uint16_t *);\n'
    preamble+='extern "C" uint16_t hes_a840_short_take();\nextern "C" void hes_a840_route_take(uint16_t *);\n'
if tiles:
    # Reuse NativeMetal's real scissor batch encoder and command decoder.
    start=orig.index('void test_gmem_scissor_union_clip_and_tile_culling()')
    probe=orig[start:orig.index('    auto expect_clip =', start)]
    probe=hes_baldur.replace(probe,'GRAS_SC_WINDOW_SCISSOR_TL(A7XX,','GRAS_SC_WINDOW_SCISSOR_TL(A8XX,')
    probe=hes_baldur.replace(probe,'((cfg.fmt == NM_FMT_RG8_UNORM) ? 2u : 4u)',
                             '(cfg.fmt == NM_FMT_RGBA16_FLOAT ? 8u : 4u)')
    probe=probe.replace('nm::pm4::IbLimits desk_a750 = desk;','').replace('desk_a750.chip_id = NM_ADRENO750_CHIP_ID;', 'desk.chip_id = NM_ADRENO840_CHIP_ID;')
    if ui:
        # A synthetic bind with the production color(0) fetch flag. Run
        # the same generated packets as a client and as WindowServer.
        probe=hes_baldur.replace(probe,'struct Cfg {','struct Cfg {\n        bool feedback=false;')
        probe=hes_baldur.replace(probe,'const NmRenderPipelinePayload pso = pso_for(',
                                 'NmRenderPipelinePayload pso = pso_for(')
        probe=hes_baldur.replace(probe,'struct PsoLink {',
                                 'if (cfg.feedback) pso.fs_flags |= 1u << 8u;\n        struct PsoLink {')
        main=main.replace(' setvbuf(stdout', '''
 if(std::getenv("HES_TEST_WS")) setprogname("WindowServer");
 setvbuf(stdout''')
        preamble+='\n#define HES_TEST_UI 1\nextern "C" void hes_a840_work_take(uint16_t *);\n'
    if options.slice_fence:
        preamble+='\n#define HES_TEST_SLICE 1\n'
        if options.pass_chain:
            preamble+='\n#define HES_TEST_CHAIN 1\n'
        if options.wide_passes:
            preamble+='\n#define HES_TEST_WIDE 1\n'
        probe=hes_baldur.replace(probe,'bool feedback=false;', 'bool feedback=false, uav=false;')
        probe=hes_baldur.replace(probe,'bp.inline_args[1] = 1u;',
            'bp.inline_args[1] = 1u; if(cfg.uav)bp.inline_args[2] |= NM_BEGIN_PASS_FLAG_HAS_UAV_WRITES;')
        probe=hes_baldur.replace(probe,'enum class Step { Scissor,','enum class Step { Barrier, Scissor,')
        probe=hes_baldur.replace(probe,'} else if (st.step == Step::Draw) {','''} else if (st.step == Step::Barrier) {
                NmCommandRecord fence=cmd(NM_CMD_BARRIER);
                fence.inline_args[0]=1u;
                cmds.push_back(fence);
            } else if (st.step == Step::Draw) {''')
        probe=hes_baldur.replace(probe,'auto run = [&]', 'unsigned slices=0, waits=0; auto run = [&]')
        if options.pass_chain:
            probe=hes_baldur.replace(probe,'bool feedback=false, uav=false;',
                'bool feedback=false, uav=false, gap=false; unsigned repeat=1;')
            probe=hes_baldur.replace(probe,'if (!cfg.p2_steps.empty()) emit_pass(2u, cfg.p2_steps);',
                '''if(cfg.gap) { NmCommandRecord nop{}; nop.opcode=NM_CMD_NOP; cmds.push_back(nop); }
        if (!cfg.p2_steps.empty())
            for (unsigned i=0;i<cfg.repeat;++i) emit_pass(2u+i, cfg.p2_steps);''')
            probe=hes_baldur.replace(probe,'unsigned slices=0, waits=0;',
                'unsigned segments=0, layouts=0, slices=0, waits=0;')
        if options.wide_passes:
            probe=hes_baldur.replace(probe,'enum class Step { Barrier,','enum class Step { Wait, Signal, Barrier,')
            probe=hes_baldur.replace(probe,'} else if (st.step == Step::Barrier) {','''} else if (st.step == Step::Wait || st.step == Step::Signal) {
                auto fence=cmd(st.step == Step::Wait ? NM_CMD_WAIT_FENCE : NM_CMD_SIGNAL_FENCE);
                cmds.push_back(fence);
            } else if (st.step == Step::Barrier) {''')
        if options.turnip_passes:
            if options.pass_cost:
                preamble+='\n#define HES_TEST_COST 1\nextern "C" void hes_a840_cost_take(uint16_t *);\n'
                probe=hes_baldur.replace(probe,'        if (cfg.layout == NM_LAYOUT_UBWC_4) {',
                    '''        if (cfg.layout==NM_LAYOUT_TILED_6_3) {
            NmA740Tiled63Layout t{};
            assert(nm_a740_compute_tiled63_layout(cfg.w,cfg.h,cfg.fmt,1u,1u,&t)==NM_EMIT_OK);
            stride=t.pixel_pitch;
            rt_sz=t.total_bo_bytes;
        }
        if (cfg.layout == NM_LAYOUT_UBWC_4) {''')
            preamble+='\n#define HES_TEST_TURNIP 1\nextern "C" void hes_a840_turnip_take(uint16_t *);\n'
            probe=hes_baldur.replace(probe,'bool feedback=false, uav=false, gap=false;',
                'unsigned extra=0; bool synthetic=false; bool feedback=false, uav=false, gap=false;')
            probe=hes_baldur.replace(probe,'fence.inline_args[0]=1u;',
                'fence.inline_args[0]=1u; if(cfg.synthetic) fence.inline_args[4]=0x48455301ULL;')
            probe=hes_baldur.replace(probe,'unsigned segments=0, layouts=0, slices=0, waits=0;',
                'unsigned ordered=0, segments=0, layouts=0, slices=0, waits=0;')
            probe=hes_baldur.replace(probe,'rp_out = rp;', '''if(cfg.extra){
            rp.color_count=2;
            auto &c=rp.colors[1];
            c=rp.colors[0];
            c.va=0;
            c.size_bytes=0;
            c.load_action=NM_LOAD_ACTION_DONT_CARE;
            c.store_action=NM_STORE_ACTION_DONT_CARE;
        }
        rp_out = rp;''')
            probe=hes_baldur.replace(probe,'const uint32_t pso_off = push_pod(pso);',
                '''auto extraPso=pso_vp;
        extraPso.link.viewport_loc=255u;
        if(cfg.extra==2) {
            extraPso.mrt.mrt_count=2;
            extraPso.mrt.mrts[1]=extraPso.mrt.mrts[0];
        }
        if(cfg.extra==3) extraPso.base.fs_flags |= 2u << 8;
        const uint32_t pso_off = cfg.extra ? push_pod(extraPso) : push_pod(pso);''')
            probe=hes_baldur.replace(probe,'bind.payload_bytes = sizeof(pso);',
                'bind.payload_bytes = cfg.extra ? sizeof(extraPso) : sizeof(pso);')
        if options.ordered_prefix:
            preamble+='\n#define HES_TEST_PREFIX 1\n'
        if options.fetch_runs:
            preamble+='\n#define HES_TEST_RUNS 1\n'
            probe=hes_baldur.replace(probe,'unsigned ordered=0, segments=0,',
                'std::string runTrace; unsigned ordered=0, segments=0,')
        if options.tile_order:
            preamble+='\n#define HES_TEST_ORDER 1\n'
            probe=hes_baldur.replace(probe,'enum class Step { Wait,','enum class Step { Plain, Reader, Wait,')
            probe=hes_baldur.replace(probe,'} else if (st.step == Step::Wait ||', '''} else if (st.step==Step::Plain || st.step==Step::Reader) {
                auto state=pso;
                if(st.step==Step::Plain) state.fs_flags &= ~(1u<<8);
                bind.payload_offset=push_pod(state);
                bind.payload_bytes=sizeof(state);
                cmds.push_back(bind);
            } else if (st.step == Step::Wait ||''')
        probe=hes_baldur.replace(probe,'return scan(b);',
            Path('hes/tests/slice-a840.inc').read_text())
    t+=probe+(Path('hes/tests/tiles-a840.inc').read_text())
    main=main.replace(' hes_geometry_and_switches();',' hes_geometry_and_switches();\n test_gmem_scissor_union_clip_and_tile_culling();')
if options.display_lists:
    main=main.rstrip()[:-1]+r'''
 if(std::getenv("HES_PACKET_FILE")){
    const bool off=std::getenv("HES_DISABLE_A840_PACKETS");
    std::printf("A840 templates default=%u scissor=%u draw=%u estimate=%u\n",
        hes_packet_hits(0),hes_packet_hits(1),hes_packet_hits(2),hes_preamble_hits());
    for(unsigned i=0;i<3;++i)assert(bool(hes_packet_hits(i))!=off);
    assert(bool(hes_preamble_hits())!=off);
 }
}
'''
(G/'test.cpp').write_text(preamble+allowed()+t+main)
flags=['c++','-std=c++20','-O1','-gline-tables-only','-DNM_HES_A840_ONLY=1',
       '-fsanitize=address,undefined','-fno-sanitize-recover=all',
       '-I'+str(N/'schema/include'), '-I'+str(P/'include'),
       '-I'+str(P/'third_party/mesa-registers/generated'), '-Ihes/tests']
if options.display_lists:
    flags.append('-DHES_TEST_PACKETS=1')
def compile_unit(path):
    obj=G/(path.name+'.o')
    subprocess.run([*flags,'-c',path,'-o',obj],check=True)
    return obj

units=[G/'test.cpp']+[P/f for f in (P/'sources.txt').read_text().splitlines()
                      if f.endswith('.cpp') and not f.endswith('_g7.cpp')]
with ThreadPoolExecutor(4) as pool:
    objs=list(pool.map(compile_unit, units))
subprocess.run([*flags,*objs,'-o',G/'host'], check=True)
env={k:v for k,v in os.environ.items() if not k.startswith(('NATIVE_METAL_','NM_A840_', 'HES_DISABLE_A840_', 'BALDUR_WS_ROUTE','HES_TEST_WS'))}
if tiles:
    subprocess.run([G/'host'],check=True,env=dict(env,HES_DISABLE_A840_TILE_BOUNDS='1'))
if ui:
    for extra in ({},{'HES_DISABLE_A840_UI_PASSES':'1'},{'BALDUR_WS_ROUTE':'0'},{'HES_DISABLE_A840_TILE_BOUNDS':'1'}):
        subprocess.run([G/'host'],check=True,env=dict(env,HES_TEST_WS='1',**extra))
if options.slice_fence:
    for key in ('HES_DISABLE_A840_SLICE_FENCE','NATIVE_METAL_SPLIT_ALL_BARRIERS'):
        subprocess.run([G/'host'],check=True,env=dict(env,HES_TEST_WS='1',**{key:'1'}))
if options.pass_chain:
    subprocess.run([G/'host'],check=True,env=dict(env,HES_TEST_WS='1',HES_DISABLE_A840_PASS_CHAIN='1'))
if options.wide_passes:
    subprocess.run([G/'host'],check=True,env=dict(env,HES_TEST_WS='1',HES_DISABLE_A840_WIDE_PASSES='1'))
if options.turnip_passes:
    subprocess.run([G/'host'],check=True,env=dict(env,HES_TEST_WS='1',HES_DISABLE_A840_TURNIP_PASSES='1'))
if options.pass_cost:
    subprocess.run([G/'host'],check=True,env=dict(env,HES_TEST_WS='1',HES_DISABLE_A840_PASS_COST='1'))
if options.tile_order:
    subprocess.run([G/'host'],check=True,env=dict(env,HES_TEST_WS='1',HES_DISABLE_A840_TILE_ORDER='1'))
subprocess.run([G/'host'],check=True,env=env)


if options.fetch_runs:
    subprocess.run([G/'host'],check=True,env=dict(env,HES_TEST_WS='1',HES_DISABLE_A840_FETCH_RUNS='1'))
if options.ordered_prefix:
    subprocess.run([G/'host'],check=True,env=dict(env,HES_TEST_WS='1',HES_DISABLE_A840_ORDERED_PREFIX='1'))
if options.display_lists:
    control,fast=G/'full.pm4',G/'fast.pm4'
    for path,settings in ((control,{'HES_DISABLE_A840_PACKETS':'1'}),(fast,{})):
        subprocess.run([G/'host'],check=True,env=dict(env,HES_TEST_WS='1',
                       HES_PACKET_FILE=str(path),**settings))
    assert fast.stat().st_size and fast.read_bytes()==control.read_bytes()
    print(f'A840 byte-identical IB1 / IB2 and patch offsets ({fast.stat().st_size} bytes)')
    subprocess.run([G/'host'],check=True,env=dict(env,HES_TEST_WS='1',HES_DISABLE_A840_FB_PAIR='1'))
    subprocess.run([G/'host'],check=True,env=dict(env,HES_TEST_WS='1',HES_DISABLE_A840_SHORT_FEEDBACK='1'))
    subprocess.run([G/'host'],check=True,env=dict(env,HES_TEST_WS='1',HES_DISABLE_A840_SPARSE_FEEDBACK='1'))
