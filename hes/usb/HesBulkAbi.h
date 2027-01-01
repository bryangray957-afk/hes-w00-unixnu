// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// One transaction per direction. Both ends deliberately transfer whole
// records so a short packet or a reset cannot splice two different writes.
#define HES_BULK_BLOCK 32768u
#define HES_BULK_VID 0x1209
#define HES_BULK_PID 1
#define HES_BULK_ALT 1
#define HES_BULK_SUBCLASS 0x48
#define HES_BULK_PROTOCOL 1
#define HES_BULK_OUT 1
#define HES_BULK_IN 0x81
#define HES_BULK_NODE "hesbulk"
#define HES_BULK_PATH "/dev/" HES_BULK_NODE

#ifdef __cplusplus
extern "C" {
#endif
// Called only from the role worker. No user pointers or addresses are
// accepted on USB, and no backing storage is exported by this interface.
int hes_bulk_register(void);
void hes_bulk_online(int online);
void hes_bulk_wait(unsigned fast);
uint64_t hes_bulk_now_ms(void);
unsigned hes_bulk_claim(unsigned direction, uint8_t *bytes);
int hes_bulk_current(unsigned direction, unsigned token);
void hes_bulk_finish(unsigned direction, unsigned token, const uint8_t *bytes, int ok);
#ifdef __cplusplus
}
#endif
