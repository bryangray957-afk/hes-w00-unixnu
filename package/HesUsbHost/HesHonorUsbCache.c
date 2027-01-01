/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <stdint.h>
#include <string.h>
#include <sys/errno.h>
int baldur_addon_fw_get_cached(const char *,const uint8_t **,uint32_t *);
/* Startup caches this entry before freeing the addon image. */
int hes_honor_usb_read_tuning(void *out,unsigned bytes)
{
    if(!out || bytes!=672U)return EINVAL;
    const uint8_t *data=NULL;
    uint32_t length=0;
    const int error=baldur_addon_fw_get_cached("usb-qmp.bin",&data,&length);
    if(error)return error;
    if(!data || length!=bytes)return EINVAL;
    memcpy(out,data,bytes);
    return 0;
}
