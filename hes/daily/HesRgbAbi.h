// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
enum { HesRgbOff, HesRgbSolid, HesRgbPulse, HesRgbWave, HesRgbRainbow };
enum { HesRgbZones=6, HesRgbAll=(1u<<HesRgbZones)-1 };
typedef struct {uint32_t mode,mask,rgb,loops;} HesRgbRequest;
typedef struct {
    uint32_t sample,target,bestRpm,fault,route,stage;
    int32_t temp,rpm;
    uint32_t duty,manualMode,manualPct;
} HesFanReadout;
typedef struct {
    uint32_t mode,pct;
} HesFanControl;
static inline int hes_fan_control_valid(const HesFanControl *c){
    return c && c->mode<=1u && (c->pct==0u || (c->pct>=20u && c->pct<=100u));
}
typedef struct {
    uint32_t online,found,available,confirmed,pending,acknowledged,errors,dark;
    int32_t power;
    uint32_t lastOffFailures;
    // Monotonic successful QSH completions. A QMI-only reply does not
    // count toward this value. Neither counter means a measured light.
    uint32_t serviceAcks,transportError,serviceError,asynchronousError;
    uint32_t registry,registryRequests,lookups;
    int32_t rpcStage,rpcResult,tftpStage;
    uint32_t routes,responses,malformed;
    // Optional tail for local diagnostics when the USB port is unavailable.
    uint32_t configReads,registryReads,emptyLookups,lookupErrors;
    HesFanReadout fan;
} HesRgbInfo;
static inline int hes_rgb_valid(const HesRgbRequest *r){
    if(!r || r->mode>HesRgbRainbow || !r->mask || r->mask>HesRgbAll ||
       r->rgb>0xffffff || r->loops>120)return 0;
    if(r->mode==HesRgbOff)return !r->rgb && !r->loops;
    if(r->mode==HesRgbSolid)return r->rgb && !r->loops;
    return r->loops && (r->mode==HesRgbRainbow?!r->rgb:!!r->rgb);
}
#ifdef __cplusplus
extern "C" {
#endif
int hes_rgb_request(const HesRgbRequest *);
int hes_fan_set(uint32_t mode,uint32_t pct);
void hes_rgb_get(HesRgbInfo *);
int hes_rgb_register(void);
#ifdef __cplusplus
}
#endif
