/*
 * Honor WIN Tablet (HES-W00 / hes-w00, SM8850P) BootShim
 *
 * Standard relocatable ARM64 Linux kernel Image header (text_offset = 0,
 * flags = 0xa) matching stock HES-W00 Android boot_a. Preserves incoming x0
 * (live ABL FDT pointer) across overlap-safe copies before jumping to FD_BASE.
 *
 * SPDX-License-Identifier: BSD-2-Clause-Patent
 */

_Head:
  adr   x1, _Payload    /* x1 = physical address of appended UEFI FD */
  b     _Start

_TextOffset:
  .quad 0

_ImageSize:
#ifdef EMBEDDED_PAYLOAD_SIZE
  .quad FD_SIZE + (EMBEDDED_PAYLOAD_SIZE) + (_Payload - _Head)
#else
  .quad FD_SIZE + (_Payload - _Head)
#endif

_Flags:
  .quad 0xa             /* 4 KiB pages, anywhere in physical RAM */

  .quad 0               /* res2 */
  .quad 0               /* res3 */
  .quad 0               /* res4 */
  .ascii "ARM\x64"      /* ARM64 Linux kernel magic */
  .long 0               /* res5 */

_Start:
#ifdef EMBEDDED_PAYLOAD_SIZE
  adr   x8, _Head
  ldr   x9, =0xC7800000
  ldr   x10, =0xCF800000
  cmp   x8, x9
  b.lo  _DstReady
  cmp   x8, x10
  b.hs  _DstReady
  mov   x9, x10
_DstReady:
  ldr   x10, =FD_BASE
  ldr   x11, =FD_SIZE
  add   x12, x10, x11
  cmp   x1, x12
  b.hs  _FdFirst

  add   x4, x1, x11
  mov   x5, x9
  ldr   x6, =EMBEDDED_PAYLOAD_SIZE
  bl    _CopyRange

  mov   x4, x1
  ldr   x5, =FD_BASE
  ldr   x6, =FD_SIZE
  bl    _CopyRange
  b     _Entry

_FdFirst:
  mov   x4, x1
  ldr   x5, =FD_BASE
  ldr   x6, =FD_SIZE
  bl    _CopyRange

  ldr   x11, =FD_SIZE
  add   x4, x1, x11
  mov   x5, x9
  ldr   x6, =EMBEDDED_PAYLOAD_SIZE
  bl    _CopyRange
  b     _Entry
#else
  mov   x4, x1
  ldr   x5, =FD_BASE
  ldr   x6, =FD_SIZE
  bl    _CopyRange
#endif

_Entry:
  dsb   sy
  isb
  ldr   x5, =FD_BASE
#ifdef EMBEDDED_PAYLOAD_SIZE
  mov   x2, x9
  ldr   x3, =EMBEDDED_PAYLOAD_SIZE
#else
  mov   x2, xzr
  mov   x3, xzr
#endif
  br    x5

_CopyRange:
  cbz   x6, _CopyDone
  cmp   x4, x5
  beq   _CopyDone
  b.hs  _CopyFwd
  add   x7, x4, x6
  cmp   x5, x7
  b.hs  _CopyFwd

  add   x4, x4, x6
  add   x5, x5, x6
_CopyBwd:
  ldp   x2, x3, [x4, #-16]!
  stp   x2, x3, [x5, #-16]!
  subs  x6, x6, #16
  b.ne  _CopyBwd
  ret

_CopyFwd:
  ldp   x2, x3, [x4], #16
  stp   x2, x3, [x5], #16
  subs  x6, x6, #16
  b.ne  _CopyFwd
_CopyDone:
  ret

_Dead:
  b     _Dead

  .ltorg

.text
.align 4

  .balign 4096

_Payload:
