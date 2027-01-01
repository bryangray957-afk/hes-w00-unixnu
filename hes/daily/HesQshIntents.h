// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "QcomGlink.h"

// .117 /soc/remoteproc-adsp@03000000/glink-edge/qcom,adsp_qrtr.
// Only the HES IPCRTR channel uses a variable-size pool. Keep the other
// GLINK clients' per-buffer stride, layout and advertisement unchanged.
#define HES_QRTR_LIMIT 0x4400u
#define HES_QRTR_COUNT 10u
#define HES_QRTR_BYTES (5u*0x800u + 3u*0x2000u + 2u*HES_QRTR_LIMIT)
static inline int hes_qrtr_profile(const char *name,uint32_t cap,uint32_t count){
    return cap==HES_QRTR_LIMIT && count==HES_QRTR_COUNT && name &&
           name[0]=='I' && name[1]=='P' && name[2]=='C' && name[3]=='R' &&
           name[4]=='T' && name[5]=='R' && !name[6];
}
static inline size_t hes_rx_bytes(const char *name,uint32_t cap,uint32_t count){
    return hes_qrtr_profile(name,cap,count)?HES_QRTR_BYTES:(size_t)cap*count;
}
static inline uint32_t hes_rx_capacity(const QcomGlinkChannel *c,unsigned i){
    if(i>=c->intent_count)return 0;
    if(!hes_qrtr_profile(c->name,c->intent_size,c->intent_count))return c->intent_size;
    return i<5?0x800u:i<8?0x2000u:HES_QRTR_LIMIT;
}
static inline size_t hes_rx_offset(const QcomGlinkChannel *c,unsigned i){
    if(!hes_qrtr_profile(c->name,c->intent_size,c->intent_count))return (size_t)i*c->intent_size;
    if(i<5)return i*0x800u;
    if(i<8)return 5u*0x800u+(i-5u)*0x2000u;
    return 5u*0x800u+3u*0x2000u+(i-8u)*HES_QRTR_LIMIT;
}
