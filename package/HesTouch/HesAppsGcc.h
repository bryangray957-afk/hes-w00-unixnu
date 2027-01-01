/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_APPS_GCC_H
#define HES_APPS_GCC_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Thread-context, retained AP clock votes shared by GPU, touch and WLAN.
 * OR-only: never drops another owner's vote. Offsets are relative to GCC.
 * No caller may independently RMW these three registers beside this owner. */
bool hes_apps_gcc_vote_or(uint32_t offset, uint32_t bits);
#ifdef __cplusplus
}
#endif
#endif
