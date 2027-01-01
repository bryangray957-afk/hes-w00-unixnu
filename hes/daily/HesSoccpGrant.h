// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// PMIC_RTR_SOCCP_APPS has one GLINK owner and one unnumbered outstanding
// intent request shared by UCSI, Alt Mode and the gauge. An ACK may be
// lost or arrive without its promised buffer. Retire only the request
// latch in that case. Never release a busy buffer, resend a queued
// payload, or shorten a 544-byte UCSI 2.x command to fit a small intent.
typedef struct {
    uint64_t until;
    unsigned backoff;
} HesSoccpGrant;

static inline int hes_soccp_grant_tick(HesSoccpGrant *timer,uint8_t *asked,uint64_t now){
    if(!*asked){
        timer->until=0;
        timer->backoff=0;
        return 0;
    }
    if(!timer->until){
        // One second fits inside the 1200 ms connector transaction.
        const unsigned seconds=timer->backoff==0?1:timer->backoff==1?4:
                               timer->backoff==2?15:60;
        timer->until=now+1000u*seconds;
        return 0;
    }
    if(now<timer->until)return 0;
    *asked=0;
    timer->until=0;
    if(timer->backoff<3)++timer->backoff;
    return 1;
}
