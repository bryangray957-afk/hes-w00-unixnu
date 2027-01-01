// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ShengAudioReach.h"
#ifdef __cplusplus
extern "C" {
#endif
// APM uses shared module identities across active graphs. These IDs must
// never alias the speaker, capture path, or their response ports.
enum { HesDpaPort=0x2003u,HesDpaDevice=0x40d0u,HesDpaPlayback=0x40d1u,
       HesDpaShmem=0x60d1u,HesDpaDec=0x60d2u,HesDpaCnv=0x60d3u,HesDpaSink=0x60d4u };
uint32_t hes_dpa_open(uint8_t *,uint32_t,uint32_t,int);
uint32_t hes_dpa_config(uint8_t *,uint32_t,uint32_t);
#ifdef __cplusplus
}
#endif
