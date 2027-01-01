"""Restore an exhausted HES-W00 slot after a trial. Caller holds the lab lock."""
import json
import re
import time
from pathlib import Path
from precheck243 import sample
from refresh146 import shell


def restore_exhausted(serial, fb, log, *, adb=shell, probe=sample, pause=time.sleep):
    pinned = json.loads(Path('private/fastboot-lab/loopback.log').read_text().splitlines()[0])['serial']
    if not pinned or serial != pinned:
        raise ValueError('target changed')
    before = probe(serial, fb)
    if before['retries'] != 0:
        return before
    for key, expected in [('hw-revision','20000'), ('battery-soc-ok','yes'),
                          ('unlocked','yes'), ('partition-size:boot_a','0x6000000')]:
        output = fb('-s', serial, 'getvar', key)
        if re.findall('^'+re.escape(key)+r':[ \t]*(.+)$', output, re.M) != [expected]:
            raise ValueError(key)

    def action(command, argument):
        result = fb('-s', serial, command, argument)
        if 'OKAY' not in result or 'FAILED' in result:
            raise ValueError(command+' not acknowledged')

    action('oem','kbladb')
    if 'KBL native VFS' not in adb(serial, 'help'):
        raise ValueError('KBL identity missing')
    for attempt in range(1,4):
        if adb(serial,'clear errorcount').strip() != 'KBL-owned errorcount cleared and verified':
            raise ValueError('KBL clear not verified')
        log('counter.jsonl',dict(stage='clear_verified',attempt=attempt))
    if probe(serial, fb) != before:
        raise ValueError('slot state changed during KBL clear')
    try:
        action('set_active','b')
    finally:
        action('set_active','a')
    pause(1)
    final = probe(serial, fb)
    if final['retries'] != 7:
        raise ValueError('slot refresh not verified')
    log('counter.jsonl',dict(stage='restored',**final))
    return final
