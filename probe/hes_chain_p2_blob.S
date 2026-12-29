/*
 * Embedded Phase-2 SILICIUM_UEFI-phase2-RELEASE.fd + FAT32/UNXNFAT1 payload
 * blob and register-only cache/MMU-off handoff for KernelBL (hes-chain-p2.efi).
 *
 * Compiled from a staging directory containing fixed filenames:
 *   uefi-phase2.fd
 *   payload.bin
 *
 * SPDX-License-Identifier: BSD-2-Clause-Patent
 */

.section .rdata,"dr"
.balign 4096
.globl g_hes_fd_start
g_hes_fd_start:
  .incbin "uefi-phase2.fd"
.globl g_hes_fd_end
g_hes_fd_end:

.balign 4096
.globl g_hes_payload_start
g_hes_payload_start:
  .incbin "payload.bin"
.globl g_hes_payload_end
g_hes_payload_end:

.text
.balign 4096
.globl hes_chain_p2_handoff
/*
 * void hes_chain_p2_handoff(
 *   const void *fd_src      [x0],
 *   uint64_t    fd_dst      [x1],
 *   uint64_t    fd_len      [x2],
 *   const void *payload_src [x3],
 *   uint64_t    payload_dst [x4],
 *   uint64_t    payload_len [x5]
 * )
 * Never returns. Zero stack accesses after DAIF mask.
 */
hes_chain_p2_handoff:
  bti   c

  mov   x10, x0         /* fd_src */
  mov   x11, x1         /* fd_dst */
  mov   x12, x2         /* fd_len */
  mov   x13, x1         /* final entry address = fd_dst (0xC6900000) */
  mov   x19, x3         /* payload_src */
  mov   x20, x4         /* payload_dst */
  mov   x21, x5         /* payload_len (512-byte multiple) */

  /* 1. Mask all interrupts (D, A, I, F). */
  msr   daifset, #0xf
  isb

  /* 2a. Copy payload_src (x19) -> payload_dst (x20), len (x21). */
  cbz   x21, .Lpl_done
  mov   x4, x19
  mov   x5, x20
  add   x6, x21, #15
  and   x6, x6, #~15
  cmp   x4, x5
  b.eq  .Lpl_done
  b.hs  .Lpl_fwd
  add   x7, x4, x6
  cmp   x5, x7
  b.hs  .Lpl_fwd

  add   x4, x4, x6
  add   x5, x5, x6
.Lpl_bwd:
  ldp   x14, x15, [x4, #-16]!
  stp   x14, x15, [x5, #-16]!
  subs  x6, x6, #16
  b.ne  .Lpl_bwd
  b     .Lpl_done

.Lpl_fwd:
  ldp   x14, x15, [x4], #16
  stp   x14, x15, [x5], #16
  subs  x6, x6, #16
  b.ne  .Lpl_fwd
.Lpl_done:

  /* 2b. Copy fd_src (x10) -> fd_dst (x11), len (x12). */
  cbz   x12, .Lfd_done
  mov   x4, x10
  mov   x5, x11
  mov   x6, x12
  cmp   x4, x5
  b.eq  .Lfd_done
  b.hs  .Lfd_fwd
  add   x7, x4, x6
  cmp   x5, x7
  b.hs  .Lfd_fwd

  add   x4, x4, x6
  add   x5, x5, x6
.Lfd_bwd:
  ldp   x14, x15, [x4, #-16]!
  stp   x14, x15, [x5, #-16]!
  subs  x6, x6, #16
  b.ne  .Lfd_bwd
  b     .Lfd_done

.Lfd_fwd:
  ldp   x14, x15, [x4], #16
  stp   x14, x15, [x5], #16
  subs  x6, x6, #16
  b.ne  .Lfd_fwd
.Lfd_done:
  dsb   sy

  /* 3a. Clean + invalidate D-cache over [fd_dst, fd_dst + fd_len). */
  mov   x4, x11
  add   x5, x11, x12
.Ldc_fd:
  cmp   x4, x5
  b.hs  .Ldc_fd_done
  dc    civac, x4
  add   x4, x4, #64
  b     .Ldc_fd
.Ldc_fd_done:

  /* 3b. Clean + invalidate D-cache over [payload_dst, payload_dst + payload_len). */
  mov   x4, x20
  add   x5, x20, x21
.Ldc_pl:
  cmp   x4, x5
  b.hs  .Ldc_pl_done
  dc    civac, x4
  add   x4, x4, #64
  b     .Ldc_pl
.Ldc_pl_done:

  /* 3c. Clean + invalidate D-cache over the handoff code page (4 KiB aligned). */
  adr   x4, hes_chain_p2_handoff
  and   x4, x4, #~0xfff
  add   x5, x4, #4096
.Ldc_self:
  cmp   x4, x5
  b.hs  .Ldc_self_done
  dc    civac, x4
  add   x4, x4, #64
  b     .Ldc_self
.Ldc_self_done:
  dsb   sy

  /* 4. Disable EL1 MMU (M, bit 0) and Data Cache (C, bit 2). */
  mrs   x9, sctlr_el1
  mov   x14, #0x5
  bic   x9, x9, x14
  msr   sctlr_el1, x9
  isb

  /* 5. Invalidate I-cache. */
  ic    iallu
  dsb   sy
  isb

  /* 6. Jump to FD entry (0xC6900000) with x0=0, x1=0, x2=payload_dst, x3=payload_size. */
  mov   x0, xzr
  mov   x1, xzr
  mov   x2, x20
  mov   x3, x21
  br    x13

.Ldead:
  b     .Ldead
