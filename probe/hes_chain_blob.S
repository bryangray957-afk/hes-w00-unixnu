/*
 * Embedded SILICIUM_UEFI-RELEASE.fd blob + register-only cache/MMU-off handoff
 * for KernelBL RAM-only chainloader (hes-chain.efi).
 *
 * SPDX-License-Identifier: BSD-2-Clause-Patent
 */

.section .rdata,"dr"
.balign 4096
.globl g_hes_fd_start
g_hes_fd_start:
  .incbin "../out/uefi/SILICIUM_UEFI-RELEASE.fd"
.globl g_hes_fd_end
g_hes_fd_end:

.text
.balign 4096
.globl hes_chain_handoff
/*
 * void hes_chain_handoff(const void *src [x0], uint64_t dst [x1], uint64_t len [x2])
 * Never returns. Zero stack accesses after DAIF mask.
 */
hes_chain_handoff:
  bti   c

  /* Save arguments into scratch registers (no stack usage from here on). */
  mov   x10, x0         /* src */
  mov   x11, x1         /* dst */
  mov   x12, x2         /* len (multiple of 64) */
  mov   x13, x1         /* final entry address = dst */

  /* 1. Mask all interrupts (D, A, I, F). */
  msr   daifset, #0xf
  isb

  /* 2. Overlap-safe 16-byte copy: src (x10) -> dst (x11), len (x12). */
  cbz   x12, .Lcopy_done
  mov   x4, x10
  mov   x5, x11
  mov   x6, x12
  cmp   x4, x5
  b.eq  .Lcopy_done
  b.hs  .Lcopy_fwd
  add   x7, x4, x6
  cmp   x5, x7
  b.hs  .Lcopy_fwd

  add   x4, x4, x6
  add   x5, x5, x6
.Lcopy_bwd:
  ldp   x14, x15, [x4, #-16]!
  stp   x14, x15, [x5, #-16]!
  subs  x6, x6, #16
  b.ne  .Lcopy_bwd
  b     .Lcopy_done

.Lcopy_fwd:
  ldp   x14, x15, [x4], #16
  stp   x14, x15, [x5], #16
  subs  x6, x6, #16
  b.ne  .Lcopy_fwd

.Lcopy_done:
  dsb   sy

  /* 3. Clean + invalidate D-cache over [dst, dst + len). */
  mov   x4, x11
  add   x5, x11, x12
.Ldc_dst:
  cmp   x4, x5
  b.hs  .Ldc_dst_done
  dc    civac, x4
  add   x4, x4, #64
  b     .Ldc_dst
.Ldc_dst_done:

  /* Clean + invalidate D-cache over the handoff code page (4 KiB aligned). */
  adr   x4, hes_chain_handoff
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

  /* 6. Jump to FD entry (dst = 0xC6900000) with x0..x3 = 0. */
  mov   x0, xzr
  mov   x1, xzr
  mov   x2, xzr
  mov   x3, xzr
  br    x13

.Ldead:
  b     .Ldead
