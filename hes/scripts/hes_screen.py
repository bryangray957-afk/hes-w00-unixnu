"""HES-W00 product display properties, scoped to the selected board manifest."""
import json
from pathlib import Path
import struct
import tomllib

KEY = 'partially-occluded-display'
CORNERS = 'has-round-cornered-mac-display'
# UniXNU-baldur's internal panel on 26C5035r. Keep its native 8-bit
# composition option separate from AirPlay and the Iceland layer ROI change.
BALDUR_BGRA = 'dyld_shared_cache_arm64e.03,5de1134,08060037,1f2003d5'
GAMUT = 'artwork-display-gamut'
SPACE = 'ideal-screen-colorspace'
DEFAULT_COLORS = {GAMUT:'Rec2020', SPACE:'P3A'}
SRGB_COLORS = {GAMUT:'sRGB', SPACE:'sRGB'}


def product_colors(nodes):
    """Accept only a complete HES or Baldur pair in a packed daily ADT."""
    product = nodes.get(('product',), {})
    for srgb, values in ((False, DEFAULT_COLORS), (True, SRGB_COLORS)):
        if all(product.get(k) == v.encode('ascii') + b'\0' for k,v in values.items()):
            return srgb
    raise ValueError('Incomplete or unknown display color properties')


def display_rows(menu_edges, bgra):
    rows = OUTLINE + (MENU_EDGES+MENU_HEIGHT if menu_edges else ())
    if bgra:
        if not menu_edges:
            raise ValueError('Baldur BGRA requires the daily HES display profile')
        rows += (BALDUR_BGRA,)
    return rows


# CoreUI's 1986 display outline, macOS 26C5035r only. Keep the four
# rounded corners but omit part 9. No OPD geometry or pixel format change.
# Reference: GuangYiDing/OPPO-Pad-Mini-macOS-Release 55fb074, board.toml.
OUTLINE = (
    'dyld_shared_cache_arm64e.03,6fcd28c,3f270071,3f230071',
    'dyld_shared_cache_arm64e.03,6fcd7b4,400900b4,4a000014',
)
# Same OPPO reference and build. Only change +/-20 to +/-31 pt at the
# leading/trailing edges and in the matching AppKit layout bounds.
MENU_EDGES = (
    'MenuBarAgent,436410,0290761e,02f0771e',
    'MenuBarAgent,447874,0090661e,00f0671e',
    'MenuBarAgent,44802c,0090661e,00f0671e',
    'MenuBarAgent,448604,0090761e,00f0771e',
    'MenuBarAgent,448e74,0190661e,01f0671e',
    'MenuBarAgent,448e9c,0290761e,02f0771e',
    'dyld_shared_cache_arm64e.03,263f27c,0090661e,00f0671e',
)


# SkyLight WS::Displays::Display::evaluate_display_parts (26C5035r).
# Use the OPPO rounded-display gate and CGRect size. The HES panel has
# different corners. Reserve 1/15 of the short edge for both menu rows
# and hit tests. A flat display or zero bounds uses the system fallback.
# ldr d0,[x19,#400] / fcmp d0,#0 / b.le 0x246c640 / ldp d1,d2,[x19,#320]
# fmin d0,d1,d2 / fmov d1,#15 / fdiv d0,d0,d1 / fcvtmu w8,d0 / cbz w8,0x246c640
MENU_HEIGHT = (
    'dyld_shared_cache_arm64e.01,246c614,e00313aa2efeff9720010034603640fd,60ca40fd0820601e2d010054610a546d',
    'dyld_shared_cache_arm64e.01,246c624,613e40fd481f00b002c145fd2108621e,2058621e01d0651e0018611e0800711e',
    'dyld_shared_cache_arm64e.01,246c634,0004421f,68000034',
)


def unoccluded(text, *, outline=False, menu_edges=False, bgra=False, srgb=False):
    spec = tomllib.loads(text)
    board = spec['board']
    if (board['name'], board['soc'], board['os_profile']) != ('hes', 'SM8850P', 'macos-27.3-26C5035r'):
        raise ValueError('Unexpected HES display profile')
    if 'product' in spec.get('adt', {}):
        raise ValueError('Refusing to replace existing product properties')
    if (menu_edges or bgra) and not outline:
        raise ValueError('Menu margins require the HES display outline')
    if outline:
        if 'text_fixups' in spec['payload'] or text.count('[payload]\n') != 1:
            raise ValueError('Refusing to mix display experiments')
        if bgra:
            donor = Path(__file__).resolve().parents[2]/'UniXNU-baldur/board.toml'
            payload = tomllib.loads(donor.read_text())['os_overrides'][board['os_profile']]['payload']
            if payload['text_fixups'].count(BALDUR_BGRA) != 1:
                raise ValueError('Baldur 26C5035r framebuffer selection changed')
        rows = display_rows(menu_edges, bgra)
        text = text.replace('[payload]\n', '[payload]\ntext_fixups = ' + json.dumps(rows) + '\n')
    # The OS profile is shared. Append only to this build's private board.
    text = text.rstrip() + '\n\n[adt.product.u32]\n' + KEY + ' = 0\n'
    if srgb:
        if not menu_edges or bgra:
            raise ValueError('sRGB requires the daily negotiated display path')
        # Only the two product strings. Keep HES identity, geometry, both
        # pixel formats and the native QuartzCore format selector intact.
        donor = Path(__file__).resolve().parents[2]/'UniXNU-baldur/board.toml'
        strings = tomllib.loads(donor.read_text())['adt']['product']['string']
        if any(strings.get(k)!=v for k,v in SRGB_COLORS.items()):
            raise ValueError('Baldur display color profile changed')
        text += '\n[adt.product.string]\n'
        text += ''.join(f'{k} = {json.dumps(v)}\n' for k,v in SRGB_COLORS.items())
    return text


def check(nodes, *, outline=False, menu_edges=False, bgra=False, srgb=False):
    product = nodes.get(('product',), {})
    if (nodes.get((), {}).get('model') != b'Mac17,11\0' or
            product.get(KEY) != struct.pack('<I', 0) or
            product.get(CORNERS) != struct.pack('<I', 1) or
            product.get('artwork-scale-factor') != struct.pack('<I', 2) or
            product.get('artwork-device-subtype') != struct.pack('<I', 1986)):
        raise ValueError('Unexpected packed display occlusion, corners, scale or model')
    if (menu_edges or bgra) and not outline:
        raise ValueError('Menu margins require the HES display outline')
    if srgb and (bgra or not menu_edges):
        raise ValueError('Unexpected sRGB framebuffer selector or profile')
    if (menu_edges or srgb) and product_colors(nodes) != srgb:
        raise ValueError('Unexpected packed display color profile')
    if outline:
        rows = display_rows(menu_edges, bgra)
        settings = {k: row['text-fixups'] for k, row in nodes.items() if 'text-fixups' in row}
        if settings != {('chosen',): b''.join(v.encode() + b'\0' for v in rows)}:
            raise ValueError('Missing or unexpected HES display adjustments')
