#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Audit saved HES fan reads and compare explicitly named timing models.

Offline only: no device access, register writes, or active-mode permission.
Register field facts were reviewed against Linux v6.18; no implementation
from that driver is included here. Neither timing model is board-validated.
"""
import argparse
from fractions import Fraction
import json
from pathlib import Path
import re

SOURCES = (0, 1024, 32768, 19200000)
PREDIVS = (1, 3, 5, 6)
MODELS = ('power_of_two', 'counter_max')
REFERENCE = {
    'version': 'Linux v6.18',
    'path': 'drivers/leds/rgb/leds-qcom-lpg.c',
    'url': 'https://raw.githubusercontent.com/torvalds/linux/v6.18/drivers/leds/rgb/leds-qcom-lpg.c',
    'sha256': '067203dfe29ced006a856742eea5d277dff68e7e468ade8d666e1d37f126d883',
    'facts': 'standard fields: size bit 2, source bits 1:0, predivider bits 6:5, exponent bits 2:0',
    'ambiguity': 'period comment uses 2^bits; calculation and get_state use 2^bits - 1',
}


def decode_clock(size_clk, prediv_clk):
    """Decode only the standard field layout observed at type 13/sub 0b."""
    for value in (size_clk, prediv_clk):
        if type(value) is not int or not 0 <= value <= 255:
            raise ValueError('register value must be an unsigned byte')
    if size_clk & 0xF8 or prediv_clk & 0x98:
        raise ValueError('reserved field bits set for the observed standard layout')
    return {
        'selector': size_clk & 3,
        'source_hz': SOURCES[size_clk & 3],
        'bits': 9 if size_clk & 4 else 6,
        'prediv': PREDIVS[prediv_clk >> 5],
        'exponent': prediv_clk & 7,
    }


def period_ns(clock, model):
    if model not in MODELS:
        raise ValueError('unknown timing model')
    if not clock['source_hz']:
        return None
    counts = (1 << clock['bits']) - (model == 'counter_max')
    return Fraction(counts * clock['prediv'] * (1 << clock['exponent']) * 10**9,
                    clock['source_hz'])


def candidates(target_ns, model, limit=3):
    """Compare clock fields only, without constructing a write sequence."""
    if type(target_ns) is not int or target_ns <= 0:
        raise ValueError('target period must be a positive integer')
    if model not in MODELS:
        raise ValueError('unknown timing model')
    found = []
    for size in (0, 4):
        for selector in range(1, 4):
            for div in range(4):
                for exponent in range(8):
                    r41, r42 = size | selector, (div << 5) | exponent
                    clock = decode_clock(r41, r42)
                    period = period_ns(clock, model)
                    error = period - target_ns
                    rank = (abs(error), -clock['bits'], -clock['source_hz'],
                            clock['prediv'], clock['exponent'])
                    found.append((rank, r41, r42, clock, period, error))
    found.sort(key=lambda item: item[0])
    return [
        {
            'r41': f'{r41:02x}', 'r42': f'{r42:02x}', **clock,
            'period_ns_numerator': period.numerator,
            'period_ns_denominator': period.denominator,
            'frequency_hz': float(Fraction(10**9, 1) / period),
            'period_error_ppm': float(error * 10**6 / target_ns),
            'exact_target': error == 0,
        }
        for _, r41, r42, clock, period, error in found[:limit]
    ]


def capture_registers(capture):
    snapshots = capture.get('pwm_snapshots', [])
    if len(snapshots) != 3:
        raise ValueError('expected three saved PWM snapshots')
    register_sets = []
    for snapshot in snapshots:
        message = snapshot['message']
        if not re.search(r'PWM b0:0x1eb .*type=13 sub=0b .*rc=0/0/0$', message):
            raise ValueError('snapshot identity or read result does not match the observed channel')
        match = re.search(r'r40=((?:[0-9a-f]{2} ){7}[0-9a-f]{2}) rc=', message)
        if not match:
            raise ValueError('incomplete saved register window')
        register_sets.append(tuple(int(value, 16) for value in match[1].split()))
    if len(set(register_sets)) != 1:
        raise ValueError('saved register snapshots disagree')
    return register_sets[0]


def analyze(capture, target_ns=40000):
    regs = capture_registers(capture)
    clock = decode_clock(regs[1], regs[2])
    return {
        'offline_only': True,
        'active_output_authorized': False,
        'capture_commit': capture.get('commit'),
        'target_period_ns': target_ns,
        'reference': REFERENCE,
        'observed': {
            'snapshots_consistent': True,
            'r40_to_r47': [f'{value:02x}' for value in regs],
            'output_enable_register_zero': regs[6] == 0,
            **clock,
            'configured_period_ns': None if not clock['source_hz'] else {
                model: str(period_ns(clock, model)) for model in MODELS
            },
            'measured_frequency_hz': None,
        },
        'timing_candidates': {model: candidates(target_ns, model) for model in MODELS},
        'limitations': [
            'Candidates describe arithmetic clock fields only, not a complete hardware setup.',
            'Neither model, output polarity, pin routing, frequency-mode state nor physical RPM has been board-validated.',
            'Disabled readback provides no measured output frequency.',
            'This analysis never widens the active peripheral allowlist or accesses a device.',
        ],
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--capture', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    if args.capture.resolve() == args.out.resolve():
        parser.error('output must not replace the input capture')
    try:
        report = analyze(json.loads(args.capture.read_text(encoding='utf-8')))
    except (ValueError, KeyError, TypeError) as exc:
        parser.error(str(exc))
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(report, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    print(f'Offline report saved: {args.out.name}; active output remains blocked')


if __name__ == '__main__':
    main()
