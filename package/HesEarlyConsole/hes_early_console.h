/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * HES-W00 early console — SM8850P Write-Combine GOP framebuffer console.
 *
 * Wired into XNU by patches/xnu-12377/0009-hes-early-console.patch
 * (guarded by -DXNU_HES_EARLY_CONSOLE=1):
 *   serial_init() -> hes_early_console_init()
 *   cnputc()      -> hes_early_console_putc(c)
 */
#ifndef HES_EARLY_CONSOLE_H
#define HES_EARLY_CONSOLE_H

#ifndef __ASSEMBLER__

/* Map the GOP framebuffer (0xFC800000, 1440x2304, stride 5760, a8r8g8b8) as
 * write-combined and draw the initial header. Idempotent; safe to call from
 * serial_init() on any core. Honours boot-arg `hes-early-console=0`. */
void hes_early_console_init (void);

/* Emit one console byte (10 = newline, 13 = carriage return, 9 = tab,
 * 8 = backspace). Safe from an IPI/exception context: drops the byte if
 * the console lock is held. */
void hes_early_console_putc (int c);

void hes_early_console_write (const char *s, unsigned long len);
void hes_early_console_puts (const char *s);
void hes_early_console_clear (void);

/* Coloured progress bar in the header: step of total with a stage caption. */
void hes_early_console_progress (unsigned int step, unsigned int total,
                                 const char *label);

/* Red "PANIC" band and border; further putc() output continues below. */
void hes_early_console_panic (const char *message);

/* 1 once the framebuffer is mapped and usable. */
int hes_early_console_ready (void);

#endif /* !__ASSEMBLER__ */

#endif /* HES_EARLY_CONSOLE_H */
