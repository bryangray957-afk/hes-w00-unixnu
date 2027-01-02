/* RAM-only PCI boundary fixture. Full real-header ARM64 compilation is separate. */
#ifndef HES_TEST_LX_PCI_H
#define HES_TEST_LX_PCI_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
#include <limits.h>
#include <errno.h>
#include "nw_abi.h"
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
typedef uint64_t u64;
typedef uint64_t phys_addr_t;
struct device { const char *name; uint64_t dma_mask; void *drvdata; };
struct pci_bus { int number; };
struct pci_dev {
  u16 subsystem_vendor, subsystem_device; struct device dev;
  u16 vendor, device; u32 irq; struct pci_bus *bus; u8 revision;
  u32 msi_cap_off; int msi_enabled; unsigned nvec; u16 msi_cap;
};
struct pci_device_id { u32 vendor, device; };
struct pci_driver {
  const struct pci_device_id *id_table;
  int (*probe)(struct pci_dev *, const struct pci_device_id *);
  void (*remove)(struct pci_dev *);
};
struct msi_desc {
  struct { u32 address_lo, address_hi, data; } msg;
  struct { struct { u8 is_64; } msi_attrib; } pci;
};
struct atomic_notifier_head { int unused; };
#define PCI_IRQ_MSI 2u
static inline void device_initialize(struct device *d) { (void)d; }
static inline void lx_log(int level, const char *fmt, ...) { (void)level; (void)fmt; }
#endif
