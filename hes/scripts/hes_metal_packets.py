"""Reuse deterministic A840 register groups. Never retain a resource or a GPU VA for replay."""
from textwrap import indent
from hes_baldur import ROOT, replace


def registers(pm):
    h=pm/'include/pm4_a740/ib_writer.hpp'
    a='    inline NmEmitStatus emit_raw_words(const uint32_t *words, uint32_t count) {'
    h.write_text(replace(h.read_text(),a,'''    // Equivalent only to the validated register / context bunch and
    // direct VS constant writes in the HES templates. One capacity check.
    inline NmEmitStatus hes_replay_registers(const uint32_t *words,uint32_t count) {
        break_sds_coalesce();
        const auto st=claim_ib1_words(count);
        if(st==NM_EMIT_OK)append_claimed_words(words,count);
        return st;
    }
    inline uint32_t hes_copy_registers(uint32_t first,uint32_t *out,uint32_t capacity) const {
        const auto n=batch_.words.size();
        if(first>=n || n-first>capacity)return 0;
        __builtin_memcpy(out,batch_.words.data()+first,(n-first)*sizeof(*out));
        return uint32_t(n-first);
    }
'''+a))
    p=pm/'src/sysmem_3d.cpp'
    s=p.read_text()
    # Wrap just the state emitters. Keep validation on every unique input,
    # avoid caching previous-dependent scissor deltas or multiple viewports.
    a='NmEmitStatus emit_viewports_scissors_state(IbWriter &writer,'
    s=replace(s,a,(ROOT/'hes/gpu/hes_registers.inc').read_text()+'\n'+a)
    def wrap(method,body):
        nonlocal s
        start=s.index('NmEmitStatus '+method+'(')
        i=s.index('{\n',start)+2
        j=s.index('\n}',i)
        original=s[i:j]
        s=s[:i]+'''    auto emit=[&]() -> NmEmitStatus {
'''+indent(original,'    ')+'''
    };
'''+body+s[j:]
    wrap('emit_viewports_scissors_state','''    if (!NM_PM4_IS_GEN8 || !pls || previous_single || count!=1u ||
        writer.chip_id()!=NM_ADRENO840_CHIP_ID || !hes_templates_enabled())return emit();
    struct Key { uint32_t w,h; NmViewportScissorPayload vp; };
    Key k{};
    k.w=max_rt_w;k.h=max_rt_h;
    std::memcpy(&k.vp,pls,sizeof(k.vp));
    const unsigned tag=pls->scissor_y+(pls->scissor_x>>2)+(pls->scissor_w>>4)+(pls->scissor_h>>3);
    return hes_registers<1,64>(writer,k,tag,emit);''')
    wrap('emit_metal_default_dynamic_state','''    if (!NM_PM4_IS_GEN8 || writer.chip_id()!=NM_ADRENO840_CHIP_ID ||
        !hes_templates_enabled())return emit();
    struct Key { uint32_t w,h,mask; };
    return hes_registers<0,128>(writer,Key{render_w,render_h,reset_mask},
        reset_mask+(render_w>>4)+(render_h>>3),emit);''')
    # Replay the address-free prologue, never a draw or a barrier. The
    # terminal pkt7 performs the original pass and dirty-domain updates.
    i=s.index('    NmEmitStatus st = NM_EMIT_OK;',s.index('NmEmitStatus emit_draw_primitives('))
    j=s.index('    const auto d0 = CP_DRAW_INDX_OFFSET_0(',i)
    original=s[i:j].rstrip()
    if original.count('writer.emit_reg32(')!=4 or original.count('emit_vs_driver_params(')!=1:
        raise ValueError('A840 direct draw prologue changed')
    s=s[:i]+'''    auto prefix=[&]() -> NmEmitStatus {
'''+indent(original,'    ')+'''
        return NM_EMIT_OK;
    };
    const unsigned bits=unsigned(emit_prim_restart) | (unsigned(emit_vfd_idx_off)<<1) |
        (unsigned(emit_vfd_inst_off)<<2) | (unsigned(emit_vs_dp)<<3);
    if (bits) {
        struct Key { uint32_t vertex,instance,offset,count,flags; };
        const bool reuse=NM_PM4_IS_GEN8 && writer.chip_id()==NM_ADRENO840_CHIP_ID &&
            (emit_prim_restart || emit_vs_dp) && hes_templates_enabled();
        const auto status=reuse ? hes_registers<2,16>(writer,
            Key{vertex_start,base_instance,vs_dp_offset_vec4,vs_dp_dwords,bits},
            vertex_start+base_instance+bits+(bits>>3),prefix) : prefix();
        if(status!=NM_EMIT_OK)return status;
    }

'''+s[j:]
    p.write_text(s)


def packets(pm,s):
    registers(pm)
    # count and divisibility already validated. Only copied elements are read.
    s=replace(s,'                NmViewportScissorPayload vps[16]{};',
               '                NmViewportScissorPayload vps[16];')
    a='std::atomic<uint64_t> g_hes_work[25]{};'
    s=replace(s,a,a+'''
#ifdef HES_TEST_PACKETS
static thread_local unsigned hes_measure_hits=0;
#endif''')
    i=s.index('                        IbWriter preamble_scratch(scratch_lim,')
    j=s.index('                        // v163 GMEM+VSC',i)
    s=s[:i]+indent((ROOT/'hes/gpu/hes_preamble.inc').read_text(),' '*24)+'\n'+s[j:]
    i=s.index('                                    IbWriter cand_pre_w(scratch_lim);')
    j=s.index('                                    IbWriter cand_seam_p2_w(scratch_lim);',i)
    s=s[:i]+'''                                    size_t hes_cand_words=0;
                                    if (hes_measure_preamble(cand_rp,cand_plan,hes_pair,nullptr,
                                                             hes_cand_words)!=NM_EMIT_OK) break;

'''+s[j:]
    s=replace(s,'cand_pre_batch.words.size()', 'hes_cand_words')
    s=replace(s,'preamble_batch = std::move(cand_pre_batch);', 'hes_pre_words=hes_cand_words;')
    s=replace(s,', preamble_batch.words.size(),',', hes_pre_words,',3)
    s=replace(s,'                                                              preamble_batch.words.size(),',
                '                                                              hes_pre_words,')
    return s+'''
#if NM_PM4_IS_GEN8 && defined(HES_TEST_PACKETS)
extern "C" unsigned hes_preamble_hits() { return nm::pm4::hes_measure_hits; }
#endif
'''
