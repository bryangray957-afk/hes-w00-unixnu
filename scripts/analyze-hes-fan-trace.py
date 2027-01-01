#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Validate the saved, single authorized stock fan trial; never access a device."""
import argparse
from decimal import Decimal
import hashlib
import json
from pathlib import Path
import re


def require(condition, message):
    if not condition:
        raise ValueError(message)


def section(text, begin, end):
    require(text.count(begin) == text.count(end) == 1, 'missing or duplicate section')
    start = text.index(begin) + len(begin)
    stop = text.index(end)
    require(start < stop, 'section order')
    return text[start:stop]


def gpio_writes(running):
    result = []
    for name, base, vin, pull, drive, mode, source in [
        ('1-07', 0x9200, 0, 4, 1, 2, 0x80 if running else 0),
        ('0-01', 0x9000, 1, 5, 2, 1, 0x82 if running else 2),
    ]:
        result.extend((name, base + reg, value) for reg, value in [
            (0x41, vin), (0x42, pull), (0x45, drive), (0x43, 0),
            (0x40, mode), (0x4A, 0), (0x44, source), (0x46, 0x80),
        ])
    return result


def analyze(text):
    require(text.splitlines().count('[AUTHORIZED_REQUEST target=7000 duration_seconds=5 backup_stop_seconds=7]') == 1,
            'not the authorized 7000 RPM / 5 second trial')
    require('PREFLIGHT' not in text and 'BACKUP_STOP_FIRED' not in text, 'preflight or backup stop')
    for marker in ('[RESTORED_TARGET_PWM_ENABLE_ZERO]', '[CLEANUP_TARGET_ZERO_RC=0]',
                   '[TRACE_INSTANCE_REMOVE_RC=0]', 'TRIAL_SHELL_EXIT=0'):
        require(text.splitlines().count(marker) == 1, 'failed or missing restoration: ' + marker)
    require(section(text, '[trial instance remaining]', '[global debugfs mounts after]').strip() == 'none',
            'trace instance remains')
    require(section(text, '[global debugfs mounts after]', '[stderr]').strip() == '', 'debugfs remains')
    require(text.split('[stderr]')[-1].strip() == '', 'capture stderr')

    snapshots = {}
    for match in re.finditer(r'\[SNAPSHOT ([a-z0-9_]+)\]\s*([^\[]+)', text):
        label, body = match.groups()
        require(label not in snapshots, 'duplicate snapshot')
        values = {}
        for line in body.strip().splitlines():
            item = re.fullmatch(r'(fan_target_rpm|fan_speed_pwm|frequency)=(\d+)', line)
            register = re.fullmatch(r'([0-9a-f]{4}): ([0-9a-f]{2})', line)
            require(item or register, 'invalid snapshot line')
            key, value = (item or register).groups()
            require(key not in values, 'duplicate snapshot field')
            values[key] = int(value, 10 if item else 16)
        expected_keys = {'fan_target_rpm', 'fan_speed_pwm', 'frequency'}
        for base, length in ((0xEB40, 8), (0x9040, 7), (0x9140, 7), (0x9240, 7)):
            expected_keys.update(f'{reg:04x}' for reg in range(base, base + length))
        require(values.keys() == expected_keys, 'incomplete snapshot')
        snapshots[label] = values
    require(list(snapshots) == ['before', 'on_1s', 'on_3s', 'after_stop'], 'snapshot sequence')
    for label, values in snapshots.items():
        running = label.startswith('on_')
        require(values['fan_target_rpm'] == (7000 if running else 0), 'target mismatch')
        pct = 29 if label == 'on_1s' else 30 if label == 'on_3s' else 0
        require(values['fan_speed_pwm'] == pct and values['frequency'] == 25000, 'PWM request mismatch')
        expected_pwm = {0x40: 0, 0x41: 3, 0x42: 0x22, 0x43: 0, 0x45: 0,
                        0x46: 0x80 if running else 0, 0x47: 0}
        if running:
            expected_pwm[0x44] = pct * 64 // 100
        for reg, value in expected_pwm.items():
            require(values[f'{0xEB00 + reg:04x}'] == value, 'PWM readback mismatch')
        for base, expected in [(0x9040, [1, 1, 5, 0, 0x82 if running else 2, 2, 0x80]),
                               (0x9140, [0, 1, 0, 0, 0, 1, 0x80]),
                               (0x9240, [2, 0, 4, 0, 0x80 if running else 0, 1, 0x80])]:
            require([values[f'{base + i:04x}'] for i in range(7)] == expected, 'GPIO mismatch')
    require(snapshots['after_stop']['eb44'] == snapshots['on_3s']['eb44'], 'unexpected residual duty')

    trace = section(text, '[FILTERED_TRACE_BEGIN]', '[FILTERED_TRACE_END]')
    counts = re.findall(r'entries-in-buffer/entries-written: (\d+)/(\d+)\s+#P:(\d+)', trace)
    require(len(counts) == 1, 'missing trace counts')
    buffered, written, cpus = map(int, counts[0])
    events = []
    for line in trace.splitlines():
        if not line.strip() or line.startswith('#'):
            continue
        match = re.search(r'\s(\d+\.\d+): (regmap_reg_read|regmap_reg_write|regmap_hw_write_start|regmap_hw_write_done|pwm_apply): (.*)$', line)
        require(match, 'unrecognized trace line')
        stamp, kind, body = match.groups()
        if kind == 'pwm_apply':
            item = re.fullmatch(r'pwmchip1\.3: period=(\d+) duty_cycle=(\d+) polarity=(\d+) enabled=(\d+) err=(-?\d+)', body)
            require(item, 'unexpected PWM channel or fields')
            data = tuple(map(int, item.groups()))
        else:
            item = re.fullmatch(r'(0-01|0-03|1-07) reg=([0-9a-f]+) (val|count)=([0-9a-f]+)', body)
            require(item, 'unexpected map or fields')
            name, reg, field, value = item.groups()
            require(field == ('count' if kind.startswith('regmap_hw') else 'val'), 'event field mismatch')
            reg = int(reg, 16)
            data = (name, reg, int(value, 10 if field == 'count' else 16))
            require((name == '0-01' and (0xEB40 <= reg <= 0xEB47 or 0x9040 <= reg <= 0x9046 or reg == 0x904A)) or
                    (name == '0-03' and 0x9140 <= reg <= 0x9146) or
                    (name == '1-07' and (0x9240 <= reg <= 0x9246 or reg == 0x924A)), 'unexpected address')
        events.append((Decimal(stamp), kind, data))
    require(buffered == written == len(events) > 0, 'trace loss or count mismatch')
    require(all(a[0] <= b[0] for a, b in zip(events, events[1:])), 'non-monotonic merged trace')
    stats = section(text, '[PRIVATE_TRACE_BUFFER_STATS]', '[CLEANUP_TARGET_ZERO_RC=0]')
    entries = re.findall(r'^entries: (\d+)$', stats, re.M)
    require(len(entries) == cpus and sum(map(int, entries)) == len(events), 'per-CPU entry mismatch')
    for key in ('overrun', 'commit overrun', 'dropped events', 'read events'):
        values = re.findall(r'^' + key + r': (\d+)$', stats, re.M)
        require(len(values) == cpus and all(int(v) == 0 for v in values), 'lost or consumed trace: ' + key)
    pending = None
    previous = None
    for _, kind, data in events:
        if kind == 'regmap_hw_write_start':
            require(pending is None, 'overlapping hardware write')
            pending = data
        elif kind == 'regmap_hw_write_done':
            require(pending == data, 'unpaired hardware write')
            pending = None
        elif kind == 'regmap_reg_write':
            require(previous == ('regmap_hw_write_done', (data[0], data[1], 1)),
                    'single write lacks its completed transfer')
        previous = (kind, data)
    require(pending is None, 'unfinished hardware write')

    applies, group, stamps = [], [], []
    for event in events:
        group.append(event)
        if event[1] != 'pwm_apply':
            continue
        phase = len(applies)
        require(phase < 3, 'extra PWM apply')
        running = phase != 2
        require(event[2] == (40000, (11600, 12000, 0)[phase], 0, int(running), 0), 'failed or unexpected apply')
        singles = gpio_writes(running) if phase in (0, 2) else []
        singles += [('0-01', 0xEB43, 0x20)]
        if running:
            singles += [('0-01', 0xEB41, 3), ('0-01', 0xEB42, 0x22)]
        singles += [('0-01', 0xEB46, 0xA4 if running else 0x24), ('0-01', 0xEB47, 1), ('0-01', 0xEB43, 0)]
        actual = [data for _, kind, data in group if kind == 'regmap_reg_write']
        require(actual == singles, 'register write values/order differ')
        hardware = [(name, reg, 1) for name, reg, _ in singles]
        if running:
            ctrl = hardware.index(('0-01', 0xEB46, 1))
            hardware[ctrl:ctrl] = [('0-01', 0xEB44, 2)]
            hardware[ctrl + 2:ctrl + 2] = [('0-01', 0xEB44, 2)]
        require([data for _, kind, data in group if kind == 'regmap_hw_write_start'] == hardware, 'bulk write order/count differs')
        glitch = [(kind, data[2]) for _, kind, data in group if kind in ('regmap_reg_read', 'regmap_reg_write') and data[:2] == ('0-01', 0xEB43)]
        require(glitch[-4:] == [('regmap_reg_read', 0), ('regmap_reg_write', 0x20),
                                ('regmap_reg_read', 0x20), ('regmap_reg_write', 0)], 'glitch read/modify/clear mismatch')
        applies.append({'enabled': running, 'period_ns': event[2][0], 'duty_ns': event[2][1],
                        'register_writes': len(singles), 'hardware_transfers': len(hardware)})
        stamps.append(event[0])
        group = []
    require(len(applies) == 3 and all(kind == 'regmap_reg_read' for _, kind, _ in group), 'missing apply or late write')
    duration = stamps[2] - stamps[0]
    require(Decimal(5) <= duration < Decimal(7), 'enabled interval outside primary trial bounds')
    return {'scope': 'saved authorized stock trial; offline validation only', 'accepted': True,
            'trace_events': len(events), 'cpu_buffers': cpus, 'trace_loss_counters_zero': True,
            'target_rpm': 7000, 'measured_rpm': None, 'pwm_enabled_interval_seconds': str(duration),
            'applies': applies, 'restored_off': True, 'instance_removed': True, 'debugfs_mounts_remaining': False,
            'bulk_payload_bytes_observed': False, 'external_waveform_measured': False, 'macos_active_validated': False}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    raw = args.capture.read_bytes()
    try:
        result = analyze(raw.decode('utf-8').replace('\r\n', '\n'))
    except ValueError as exc:
        parser.error(str(exc))
    result['capture_sha256'] = hashlib.sha256(raw).hexdigest()
    output = json.dumps(result, indent=2) + '\n'
    if args.output:
        args.output.write_text(output, encoding='utf-8')
    print(output, end='')


if __name__ == '__main__':
    main()
