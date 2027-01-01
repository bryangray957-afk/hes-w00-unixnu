"""Versioned NativeMetal texture markers for the HES desktop."""
from pathlib import Path
import re

# Stable IDs. The two 3D mip rejection sites share a message in NativeMetal.
SITES = [''] + """
invalid_dev_or_desc unsupported_sample_count unmapped_fmt 3d_mips_unsupported
3d_mips_unsupported 3d_mips_alloc_err ubwc_sample_count_err ubwc_depth_array_explicit_err
tiled63_depth_mips_unsupported tiled63_layout_err depth_alloc_err tiled63_sample_count_err
mip_layout_err mip_alloc_err msaa_mips_unsupported linear_alloc_overflow
unmapped_fmt zero_bpr_or_unmapped_fmt slice_stride_overflow resource_alloc_err sample_count_err
invalid_args msaa_iosurface_unsupported plane_oob iosurface_lock_err iosurface_empty_geom
plane_before_surf plane_past_alloc plane_geom_overflow pin_size_overflow pin_range_overflow
zero_plane_bytes ycbcr_plane1_geom_err ycbcr_plane1_oob ycbcr_plane1_zero
iosurface_unsupported_fmt_or_dims iosurface_p0_bounds_err iosurface_p1_bounds_err
iosurface_alloc_err iosurface_view_err ycbcr_plane1_err shadow_mixed_direct_err
shadow_p0_root_err shadow_p0_view_err shadow_p0_direct_view_err shadow_p1_root_err
shadow_p1_view_err shadow_p1_direct_view_err direct shadow
""".split()
CLIENTS = ('', 'WindowServer', 'Dock', 'Finder', 'SystemUIServer', 'ControlCenter',
           'WallpaperAgent', 'loginwindow')
FORMATS = ('未指定', 'BGRA8', 'BGRA8 sRGB', 'RGBA16F', 'RGBA8', 'RGBA8 sRGB', 'BGR10A2', '其他')


def instrument(source):
    """Modify only the generated plugin, leaving its allocation decisions intact."""
    path = source/'objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm'
    text = path.read_text()
    declaration = 'static void nm_v2_log_nil_tex(const char *method, const char *reason,'
    helper = (Path(__file__).resolve().parents[1]/'gpu/texture_marker.inc').read_text()
    if text.count(declaration)!=1:
        raise ValueError('NativeMetal nil texture diagnostic signature changed')
    start = text.index(declaration)
    end = text.index('    char errBuf[384];',start)
    text = text[:start]+helper+'\n'+text[start:end].replace(
        'nm_v2_log_nil_tex(', 'nm_v2_log_nil_tex(NMV2DeviceState *hesState, unsigned hesSite, ')+(
        '    nm_hes_texture(hesState, desc, hesSite, rc);\n')+text[end:]
    sites = []
    def number(m):
        sites.append(m[2])
        site=len(sites)
        method=('newTextureWithDescriptor:' if site<=16 else
                'newLinearTextureWithDescriptor:' if site<=21 else
                'newTextureWithDescriptor:iosurface:plane:')
        if method!=m[1]:
            raise ValueError('NativeMetal texture method changed')
        return m[0].replace('nm_v2_log_nil_tex(',f'nm_v2_log_nil_tex(st, {site}, ')
    text = re.sub(r'nm_v2_log_nil_tex\("([^"]+)", "([^"]+)"',number,text)
    if sites!=SITES[1:49]:
        raise ValueError('NativeMetal texture diagnostics changed')
    begin=text.index('    NM_CPUPROF_SCOPE(kNmProfNewTexIOS);',start)
    end=text.index('\n}',begin)
    body=text[begin:end]
    if body.count('return tex;')!=2:
        raise ValueError('NativeMetal IOSurface import paths changed')
    for indent,site in ((12,49),(4,50)):
        anchor='\n'+' '*indent+'return tex;'
        if body.count(anchor)!=1:
            raise ValueError('NativeMetal IOSurface return changed')
        body=body.replace(anchor,'\n'+' '*indent+
                          f'nm_hes_texture(st, desc, {site}, 0, surfFourCC);'+anchor)
    path.write_text(text[:begin]+body+text[end:])


def decode(msg):
    m=re.fullmatch(r'TEX ([1-7]) ([0-9a-f]{4})',msg)
    if not m:return None
    client=CLIENTS[int(m[1])]
    value=int(m[2],16)-0x2000
    site=value>>8
    if not 0<site<len(SITES):return None
    fmt=FORMATS[(value>>5)&7]
    size='1440×2304' if value&16 else '非全屏或尺寸未知'
    usage='声明渲染目标' if value&8 else '未声明渲染目标'
    if site>=49:
        if not value&16 or value&4:return None
        source=('其他','BGRA','&BGA','RGhA')[value&3]
        kind='直接导入' if site==49 else '通过中间缓冲导入'
        return f'{client} {kind} {size} IOSurface {source}，纹理 {fmt}，{usage}'
    method='普通纹理' if site<=16 else '线性纹理' if site<=21 else 'IOSurface 纹理'
    rc='非零' if value&4 else '零'
    return (f'{client} {method}创建失败，{SITES[site]}，{fmt}，{size}，{usage}，'
            f'存储模式 {value&3}，诊断码{rc}')
