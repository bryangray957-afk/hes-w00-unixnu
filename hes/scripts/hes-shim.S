// ARM64 Image, one page of code followed by the FD and the diagnostic FAT.
#ifdef HES_BOOT_MENU
#if !defined(HES_DAILY) || !defined(HES_QUIET_BOOT)
#error "The boot menu requires the HES daily desktop profile"
#endif
#define HES_ENTRY_PROBE 1
#endif
#if defined(HES_ENTRY_PROBE) && (!defined(HES_QUIET_BOOT) || (defined(HES_DAILY) && !defined(HES_BOOT_MENU)))
#error "Select the HES desktop control or the daily boot menu"
#endif
#if defined(HES_DIRECT_DAILY) || defined(HES_YK_DAILY)
#if !defined(HES_DAILY) || !defined(HES_QUIET_BOOT) || defined(HES_ENTRY_PROBE) || defined(HES_COMPACT_MENU)
#error "The direct daily entry requires quiet direct boot"
#endif
// aLbAJf and YkNyaZ copy path, extended only to the end of the complete daily image.
#ifdef HES_EXTERNAL_SEED
#define PAYLOAD_SIZE 0x2600000
#define PAYLOAD_END 0xad600000
#elif defined(HES_EXTERNAL_ADSP)
#define PAYLOAD_SIZE 0x3000000
#define PAYLOAD_END 0xae000000
#else
#define PAYLOAD_SIZE 0x3800000
#define PAYLOAD_END 0xae800000
#endif
#elif defined(HES_DAILY)
// Keep the entire 76 MiB EFI reservation, regardless of the stored size.
#ifdef HES_COMPACT_MENU
#ifndef HES_BOOT_MENU
#error "A compact daily test requires the diagnostic menu"
#endif
#define PAYLOAD_SIZE 0x2600000
#define PAYLOAD_ZERO 0x2600000
#else
#define PAYLOAD_SIZE 0x3800000
#define PAYLOAD_ZERO 0x1400000
#endif
#define PAYLOAD_END 0xafc00000
#else
#define PAYLOAD_SIZE 0x2600000
#define PAYLOAD_END 0xad600000
#endif
#define COPY_END (0x100000 + PAYLOAD_SIZE)
#define IMAGE_SIZE (0x1000 + COPY_END)
.text
.global _start
_start:
    b enter
    nop
    .quad 0
    .quad IMAGE_SIZE
    .quad 0xa
    .quad 0,0,0
    .ascii "ARM\x64"
    .word 0
enter:
    adr x4, _start
    mov x5, #COPY_END
    add x6, x5, #4096
    add x6, x4, x6
    mov x7, #0xaa100000
    cmp x6, x7
    b.ls safe
    mov x8, #PAYLOAD_END
    cmp x4, x8
    b.lo stop
safe:
#ifdef HES_ENTRY_PROBE
    // HES-W00 GOP, 1440 x 2304 x 4, no change to display hardware.
    // The overlap guard must succeed before touching the framebuffer.
    mov x12, #0xfc800000
    add x12, x12, #180, lsl #12
    add x12, x12, #256
    mov w13, #0xff00
    bl entry_square
#endif
#ifndef HES_QUIET_BOOT
    mov x12, #0xfc800000
    add x12, x12, #180, lsl #12
    mov w13, #0xff00
    bl stripe
#endif
    add x4, x4, #4096
    mov x5, x7
    mov x6, #0x100000
    bl copy
    // Restore the erased FD tail before entering SEC.
    mov x6, #0x200000
    mov x9, #-1
fill:
    stp x9,x9,[x5],#16
    subs x6,x6,#16
    b.ne fill
    mov x5, #0xab000000
    mov x6, #PAYLOAD_SIZE
    bl copy
#ifdef PAYLOAD_ZERO
    mov x6, #PAYLOAD_ZERO
zero_tail:
    stp xzr,xzr,[x5],#16
    subs x6,x6,#16
    b.ne zero_tail
#endif
#ifndef HES_QUIET_BOOT
    mov w13, #0xffff
    bl stripe
#endif
    dsb sy
    ic iallu
#ifdef HES_ENTRY_PROBE
    mov x12, #0xfc800000
    add x12, x12, #180, lsl #12
    add x12, x12, #768
    mov w13, #0xffffff
    bl entry_square
#endif
#ifndef HES_QUIET_BOOT
    mov w13, #0xffff
    bl stripe
#endif
    dsb sy
    isb
    br x7
#ifdef HES_ENTRY_PROBE
// 96 x 96 pixels. No timer, persistent memory, or reset operation.
entry_square:
    mov x16, #5760
    mov x17, #96
1:
    mov x14, x12
    mov x15, #48
2:
    stp w13, w13, [x14], #8
    subs x15, x15, #1
    b.ne 2b
    add x12, x12, x16
    subs x17, x17, #1
    b.ne 1b
    dsb sy
    ret
#endif
#ifndef HES_QUIET_BOOT
stripe:
    mov x15, #0x10000
    add x14, x15, #0x2000
paint:
    stp w13,w13,[x12],#8
    subs x14,x14,#8
    b.ne paint
    dsb sy
    ret
#endif
copy:
    ldp x9,x10,[x4],#16
    stp x9,x10,[x5],#16
    subs x6,x6,#16
    b.ne copy
    ret
stop:
    wfe
    b stop
.balign 4096,0
