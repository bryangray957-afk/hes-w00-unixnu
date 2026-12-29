#!/usr/bin/env python3
"""List the board.toml values of the Honor WIN Tablet (HES-W00) that are still unresolved.

In Format 2 the unixnu driver builds the Apple Device Tree from board.toml and the DTS, so this file
no longer generates a tree and board.toml does not reference it. The name is kept for old links.
Exit status: 0 when nothing is unresolved, 1 otherwise.

    python3 scripts/make-hes-w00-adt.py
"""
import sys
import tomllib
from pathlib import Path

BOARD = Path(__file__).resolve().parents[1] / 'board.toml'
MARKERS = ('TODO_LIVE_ADB', 'TODO_FIRST_UEFI')


def missing(value, path=''):
    """Yield (marker, dotted path) for every field that still holds a marker."""
    if isinstance(value, dict):
        for key, item in value.items():
            yield from missing(item, f'{path}.{key}' if path else key)
    elif isinstance(value, list):
        for index, item in enumerate(value):
            yield from missing(item, f'{path}[{index}]')
    elif value in MARKERS:
        yield value, path


def main():
    fields = list(missing(tomllib.loads(BOARD.read_text(encoding='utf-8'))))
    for marker, field in fields:
        print(f'{marker}: {field}')
    print(f'{len(fields)} unresolved fields')
    return 1 if fields else 0


if __name__ == '__main__':
    sys.exit(main())
