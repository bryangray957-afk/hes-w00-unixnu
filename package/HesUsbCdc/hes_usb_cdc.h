/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * HES-W00 USB CDC-ACM early console — SM8850P DWC3 at 0x0A600000.
 *
 * Wired into XNU by patches/xnu-12377/0009-hes-early-console.patch
 * (guarded by -DXNU_HES_USB_CDC=1):
 *   arm_init()              -> hes_usb_cdc_init()
 *   cnputc() / kprintf()    -> hes_usb_cdc_putc(c)
 *   panic paths             -> hes_usb_cdc_panic()
 *   kernel_bootstrap_thread -> hes_usb_cdc_thread_start()
 */
#ifndef HES_USB_CDC_H
#define HES_USB_CDC_H

#ifndef __ASSEMBLER__

/* Bring up the inherited DWC3 as a polled CDC-ACM port (VID 0x1209,
 * PID 0x4857). Idempotent; honours boot-arg `hes-usb-cdc=0/1/2`. */
void hes_usb_cdc_init (void);

/* Queue one console byte. On a newline the boot CPU polls the DWC3 for a
 * small budget so the ring drains even before the poll thread starts. */
void hes_usb_cdc_putc (int c);

void hes_usb_cdc_write (const char *s, unsigned long len);
void hes_usb_cdc_poll (void);
void hes_usb_cdc_flush (void);

/* Drain the ring to the host from a panic context (bounded). */
void hes_usb_cdc_panic (void);

/* Optional 1 ms poll thread (call from kernel_bootstrap_thread). */
void hes_usb_cdc_thread_start (void);

int hes_usb_cdc_ready (void);
const char *hes_usb_cdc_error (void);

/* Quiesce early polled CDC-ACM before a future host driver claims DWC3. */
void hes_usb_cdc_quiesce (void);

#endif /* !__ASSEMBLER__ */

#endif /* HES_USB_CDC_H */
