/* RAM platform types; production header compilation is verified separately. */
#ifndef HES_TEST_MHI_OS_H
#define HES_TEST_MHI_OS_H
#include "lx_pci.h"
#define __iomem
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define SZ_512K 0x80000u
#define DMA_TO_DEVICE 1
#define DMA_FROM_DEVICE 2
static inline void *dev_get_drvdata(struct device *d) { return d->drvdata; }
void *lx_alloc(size_t bytes, int zero);
void lx_free(void *memory);
void lx_delay_ms(unsigned ms);
#endif
