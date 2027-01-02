#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Verify the unmodified 26C5035r host family's mapper and power-up ABI.

This is an offline compatibility test. It uses the same original collection
and xHCI manifest as the board build and does not write either input.
"""
import hashlib
import json
from pathlib import Path
import struct
import sys
from unittest.mock import patch

import capstone

ROOT = Path(__file__).resolve().parents[2]
MASK = (1 << 64) - 1
XHCI = "12AppleUSBXHCI"
RING = "23AppleUSBXHCICommandRing"
BUFFER = "37AppleUSBHostDMABufferMemoryDescriptor"
REQUEST = "32AppleUSBHostControllerDMACommand"


def require(ok, what):
    if not ok:
        raise ValueError("unexpected 26C5035r USB host ABI at " + what)


class Collection:
    def __init__(self, path, abi):
        self.raw = path.read_bytes()
        require(hashlib.sha256(self.raw).hexdigest() == abi['kernelcache_sha256'], "collection")
        self.slots = abi['slots']
        self.cs = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_ARM)
        self.cs.detail = True
        self.segs = []
        self.symbols = {}
        self.stubs = []
        for off, kind, size in self.commands(0):
            if kind == 25:
                va, _, pos, count = self.unpack('4Q', off + 24)
                self.segs.append((va, pos, count))
            elif kind == 0x80000035:  # LC_FILESET_ENTRY
                loc, key = self.unpack('QI', off + 16)
                name = self.raw[off+key:off+size].split(b'\0')[0].decode()
                if name in ('com.apple.kernel', 'com.apple.iokit.IOUSBHostFamily',
                            'com.apple.driver.usb.AppleUSBXHCI'):
                    self.index(loc)
        self.base = self.segs[0][0]
        self.addr = {v: k for k, v in self.symbols.items()}
        self.prefix = self.base & ~0xffffffff

    def unpack(self, fmt, offset):
        return struct.unpack_from('<' + fmt, self.raw, offset)

    def commands(self, header):
        off = header + 32
        for _ in range(self.unpack('I', header + 16)[0]):
            kind, length = self.unpack('II', off)
            yield off, kind, length
            off += length

    def index(self, header):
        for off, kind, _ in self.commands(header):
            if kind == 2:  # LC_SYMTAB, offsets are collection-relative
                start, count, strs, length = self.unpack('4I', off + 8)
                for i in range(count):
                    key, addr = self.unpack('I4xQ', start + i*16)
                    if addr and key < length:
                        end = self.raw.find(b'\0', strs + key, strs + length)
                        self.symbols[addr] = self.raw[strs+key:end].decode(errors='replace')
            if kind == 25:
                for i in range(self.unpack('I', off + 64)[0]):
                    name, addr, size = self.unpack('16s16xQQ', off + 72 + i*80)
                    if name.rstrip(b'\0') == b'__auth_stubs':
                        self.stubs.append(range(addr, addr+size, 16))

    def read(self, va, n):
        for start, pos, size in self.segs:
            if start <= va and va+n <= start+size:
                off = pos + va-start
                return self.raw[off:off+n]
        raise ValueError("unmapped collection address")

    def target(self, ptr):
        return self.base + (struct.unpack('<Q', self.read(ptr, 8))[0] & 0x3fffffff)

    def method(self, name, offset, method):
        addr = self.target(self.addr['__ZTV' + name] + 16 + offset)
        require(method in self.symbols[addr], method)
        if name == XHCI:
            require(addr == int(self.slots[offset//8][0], 16), method + ' manifest')
        return addr

    def ins(self, pc):
        va = self.prefix | pc
        return next(self.cs.disasm(self.read(va, 4), va))

    def expect(self, pc, op, args=None):
        inst = self.ins(pc)
        require(inst.mnemonic == op and
                (args is None or inst.op_str == args), hex(pc))
        return inst

    def branch(self, pc, op, symbol):
        dest = self.expect(pc, op).operands[0].imm & MASK
        if any(dest in section for section in self.stubs):
            page, add, load, branch = self.cs.disasm(self.read(dest, 16), dest)
            require((page.mnemonic, add.mnemonic, load.mnemonic, branch.mnemonic) ==
                    ('adrp', 'add', 'ldr', 'braa'), symbol)
            dest = self.target((page.operands[1].imm + add.operands[2].imm) & MASK)
        require(symbol in self.symbols.get(dest, ''), symbol)


def verify(kc):
    op = kc.expect
    # The board uses Sheng/Baldur's 26C5035r 32-bit register accessor.
    # The original writes only (base+offset, value) through the I/O helper.
    kc.method(XHCI, 420*8, 'AppleUSBXHCI10regWrite32Eyjj')
    op(0xb46c77c, 'add', 'x0, x1, w2, uxtw')
    op(0xb46c780, 'mov', 'x1, x3')
    kc.branch(0xb46c784, 'b', 'ml_io_write32')
    # Power-up runs the inherited reset before starting its own schedule.
    kc.method(XHCI, 400*8, 'AppleUSBXHCI5reset')
    op(0xb466a04, 'mov', 'x17, #0xc80')
    op(0xb466a18, 'blraa', 'x8, x16')
    op(0xb4679e4, 'orr', 'w3, w0, #2')
    op(0xb4679fc, 'blraa', 'x9, x17')

    # The controller asks its provider for an IOMapper, caches the result,
    # and supplies it to descriptor factories and both interrupter variants.
    kc.method(XHCI, 344*8, 'AppleUSBHostController10copyMapper')
    op(0xb248998, 'ldr', 'x0, [x19, #0x310]')
    op(0xb2489b0, 'mov', 'x17, #0xac0')
    op(0xb2489c4, 'blraa', 'x8, x16')
    op(0xb2489c8, 'str', 'x0, [x19, #0x310]')
    op(0xb2576fc, 'ldr', 'x0, [x0, #0x88]')
    kc.branch(0xb257718, 'b', 'IOMapper19copyMapperForDevice')
    for pc in (0xb4565fc, 0xb456d18, 0xb456ef0):
        op(pc, 'ldr', 'x5, [x19, #0x310]')
        kc.branch(pc + 20, 'bl', BUFFER + '17inTaskWithOptions')
    op(0xb45776c, 'ldr', 'x2, [x19, #0x310]')
    kc.branch(0xb457780, 'bl', 'InterrupterMSI14withParameters')
    kc.branch(0xb457788, 'bl', 'Interrupter14withParameters')

    # Command ring -> wired descriptor -> IODMACommand. Check both virtual
    # factories against the original vtables rather than inferring from names.
    kc.method(XHCI, 412*8, 'AppleUSBXHCI17createCommandRing')
    op(0xb4577b8, 'ldr', 'x3, [x19, #0x310]')
    op(0xb4577c4, 'mov', 'x17, #0xce0')
    op(0xb4577d8, 'blraa', 'x8, x16')
    kc.branch(0xb469614, 'b', RING + '14withParameters')
    op(0xb4788f8, 'mov', 'x20, x3')
    op(0xb478978, 'ldr', 'x9, [x16, #0x1d0]')
    op(0xb47898c, 'mov', 'x4, x20')
    op(0xb478998, 'blraa', 'x9, x17')
    kc.method(RING, 0x1d0, '18initWithParameters')
    op(0xb4789fc, 'mov', 'x20, x4')
    op(0xb478b70, 'mov', 'x5, x20')
    kc.branch(0xb478b74, 'bl', BUFFER + '17inTaskWithOptions')
    op(0xb2c3bb4, 'mov', 'x20, x5')
    op(0xb2c3c3c, 'ldr', 'x9, [x16, #0x320]')
    op(0xb2c3c58, 'mov', 'x6, x20')
    op(0xb2c3c64, 'blraa', 'x9, x17')
    kc.method(BUFFER, 0x320, '21initInTaskWithOptions')
    op(0xb2c3ccc, 'mov', 'x21, x6')
    op(0xb2c3df0, 'mov', 'x6, x21')
    kc.branch(0xb2c3df8, 'bl', 'IODMACommand17withSpecification')
    # kIOMemoryMapperNone must reach the physical implementation without
    # querying the very DMA command the board mapper is preparing.
    op(0xb2c40d0, 'tbnz', 'w3, #0xb, #0xfffffe000b2c412c')
    op(0xb2c40d4, 'ldr', 'x0, [x8, #0xe8]')
    op(0xb2c4138, 'ldr', 'x16, [x9, #0x168]')
    op(0xb2c4168, 'braa', 'x16, x17')

    # Request pool has a separate path, chosen only for a non-null mapper.
    op(0xb44e9cc, 'mov', 'x17, #0xac0')
    op(0xb44e9dc, 'blraa', 'x8, x16')
    op(0xb44e9e0, 'cbz', 'x0, #0xfffffe000b44eaa4')
    op(0xb44ea58, 'ldr', 'x2, [x19, #0x60]')
    kc.branch(0xb44ea78, 'bl', REQUEST + '11withService')
    op(0xb2c8f08, 'mov', 'x22, x2')
    op(0xb2c8f84, 'ldr', 'x9, [x16, #0x238]')
    op(0xb2c8f94, 'mov', 'x3, x22')
    op(0xb2c8fa8, 'blraa', 'x9, x17')
    kc.method(REQUEST, 0x238, '15initWithService')
    op(0xb2c9024, 'mov', 'x24, x3')
    op(0xb2c90bc, 'mov', 'x17, #0xac0')
    op(0xb2c90d0, 'blraa', 'x8, x16')
    op(0xb2c90d4, 'mov', 'x24, x0')
    op(0xb2c90f8, 'mov', 'x4, x24')
    op(0xb2c9108, 'blraa', 'x8, x17')


if __name__ == '__main__':
    abi = json.loads((ROOT/'iceland/package/usb-xhci-26C5035r.json').read_text())
    fixture = Path(sys.argv[1]) if len(sys.argv) == 2 else ROOT/'private/d12-work/mac17j'
    collection = Collection(fixture, abi)
    verify(collection)
    # Substitute one incompatible operation at a time in the test reader
    # (e.g. pass mapper as x2 instead of x3). No change to the collection.
    original = collection.ins
    for pc, substitute in ((0xb46c780, 0xb46c77c), (0xb466a04, 0xb2489b0), (0xb4577b8, 0xb45776c),
                           (0xb478b70, 0xb47898c), (0xb2c3df0, 0xb2c3c54),
                           (0xb2c40d0, 0xb2c40d4), (0xb2c90f8, 0xb2c90f4)):
        with patch.object(collection, 'ins', lambda a: original(substitute if pc == a else a)):
            try:
                verify(collection)
            except ValueError as err:
                require(str(err).endswith(hex(pc)), 'negative test')
            else:
                raise AssertionError(f'accepted incompatible argument at {pc:#x}')
    print("HES 26C5035r: xHCI write32, reset, provider IOMapper, interrupters, command ring, DMA buffers, physical lookup, request pool and seven negative controls OK")
