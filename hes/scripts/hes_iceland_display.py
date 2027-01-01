"""Only the two QuartzCore settings from Iceland ed9dc17c for 26C5035r."""
from pathlib import Path
import os
import tomllib
from hes_persona_adt import parse

PROFILE = 'macos-27.3-26C5035r'
BOARD = Path(__file__).resolve().parents[2] / 'iceland/board.toml'
# The board manifest alone lacks the display arguments in the v15 receipt.
# Only these shared graphics options are portable to the HES panel.
COMMON = (
    'offline-mobile-graphics-load=1', 'offline-legacy-register=1', 'offline-legacy-gop=1',
    'offline-legacy-unit-scale=2', 'offline-legacy-pm=1', 'offline-legacy-validate=1',
    'offline-legacy-transfer=1', 'offline-legacy-cpu-present=1', 'offline-legacy-phase=4',
    'fb-half=2', 'ca-triple-buffer=1', 'ca-free-wakeup=1', 'ci-mps=0', 'vsync=60',
    'gpu-metal=1', 'gpu-addon=1',
)
HANDOFF = ('gpu-bundle-system=1', 'fb-gpu=1', 'fb-bgra=1')
FIXUPS = (
    'dyld_shared_cache_arm64e.03,5de1134,08060037,1f2003d5',  # framebuffer_pixel_format
    'dyld_shared_cache_arm64e.03,5b6ce84,8a782036,2a062036',  # prepare_layers_roi
)


def requested(env=os.environ):
    flags = {env[k] for k in ('HES_ICELAND_DISPLAY', 'HES_CA_BGRA') if k in env}
    if flags and flags not in ({'0'}, {'1'}):
        raise ValueError('HES_ICELAND_DISPLAY and legacy HES_CA_BGRA must agree and be 0 or 1')
    return '1' in flags


def settings(profile, board=BOARD):
    source = tomllib.loads(board.read_text())
    if (profile != PROFILE or source['board']['os_profile'] != PROFILE or
            source['board']['name'] != 'iceland' or source['board']['soc'] != 'SM8850P' or
            tuple(source['payload']['text_fixups']) != FIXUPS):
        raise ValueError('Expected Iceland ed9dc17c QuartzCore pair for ' + PROFILE)
    return source['payload']['text_fixups']


def check_adt(adt, enabled):
    # The loader reads /chosen. Matching a byte pattern elsewhere in the
    # tree would pass an image whose fixes are never applied.
    entries = {node: row['text-fixups'] for node, row in parse(adt).items()
               if 'text-fixups' in row}
    data = b''.join(v.encode() + b'\0' for v in FIXUPS)
    if entries != ({('chosen',): data} if enabled else {}):
        raise ValueError('Packed ADT does not match the selected QuartzCore configuration')


def check_args(args):
    for flag in COMMON + HANDOFF:
        key = flag.partition('=')[0]
        if [a for a in args if a.partition('=')[0] == key] != [flag]:
            raise ValueError('Missing or conflicting Iceland setting ' + flag)
