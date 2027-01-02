/* The PCI endpoint for the WiFi driver, over the board's PCIe0 access: config space through a platform hook, the register window mapped by
 * the board, message interrupts raised into the dispatcher. */
#include "lx_pci.h"
#include "lx_plat.h"
#include "nw_board.h"

const struct nw_board *nw_board;
struct atomic_notifier_head lx_panic_list;
static struct pci_driver *g_drv;
static struct pci_dev g_dev;
static struct msi_desc g_msi[32];
static struct pci_bus g_bus = { 1 };
static struct {
  const struct nw_board *board;
  struct pci_dev *device;
  struct nw_msi_lease lease;
  u32 control;
  unsigned capability;
  bool reserved, published, releasing, quarantined;
} g_irq;
static int g_pci_fault;

int nw_pci_resources_retained(void) { return g_irq.reserved; }
static void pci_fault(int error) {
  if (!g_pci_fault) {
    g_pci_fault = error ? error : -EIO;
    if (nw_board && nw_board->io_fault) nw_board->io_fault(g_pci_fault);
  }
}
static bool bar_span(const void *address, size_t bytes) {
  if (!nw_board || !nw_board->bar || !bytes || !nw_board->bar_len) return false;
  uintptr_t base = (uintptr_t)nw_board->bar, at = (uintptr_t)address;
  return base <= UINTPTR_MAX - (nw_board->bar_len - 1) && at >= base &&
      bytes <= nw_board->bar_len && at - base <= nw_board->bar_len - bytes;
}

int nw_io_error(void) { return g_pci_fault; }
int nw_io_fail(int error) {
  pci_fault(error < 0 ? error : -EIO);
  return g_pci_fault;
}
int nw_mmio_check(const volatile void *address, size_t bytes) {
  if (g_pci_fault) return g_pci_fault;
  if (!nw_board || !nw_board->io_fault || ((uintptr_t)nw_board->bar & 3) || ((uintptr_t)address & 3) ||
      (bytes & 3) || !bar_span((const void *)address, bytes)) return nw_io_fail(-EFAULT);
  return 0;
}
static u32 mmio_load_word(const volatile void *address) {
  u32 value;
#if defined(__aarch64__)
  __asm__ volatile("ldr %w0, [%1]\n\tdsb ld" : "=r"(value) : "r"(address) : "memory");
#else
  value = *(const volatile u32 *)address;
  __atomic_thread_fence(__ATOMIC_ACQUIRE);
#endif
  return value;
}
static void mmio_store_word(volatile void *address, u32 value) {
#if defined(__aarch64__)
  __asm__ volatile("dsb sy\n\tstr %w0, [%1]" : : "r"(value), "r"(address) : "memory");
#else
  __atomic_thread_fence(__ATOMIC_RELEASE);
  *(volatile u32 *)address = value;
#endif
}
int nw_mmio_read32(const volatile void *address, u32 *value) {
  if (!value) return nw_io_fail(-EINVAL);
  *value = 0;
  int rc = nw_mmio_check(address, sizeof(u32));
  if (rc) return rc;
  *value = mmio_load_word(address);
  return 0;
}
int nw_mmio_write32(volatile void *address, u32 value) {
  int rc = nw_mmio_check(address, sizeof(u32));
  if (rc) return rc;
  mmio_store_word(address, value);
  return 0;
}
static bool normal_span(const void *address, size_t bytes) {
  uintptr_t at = (uintptr_t)address;
  if (!address || !bytes || at > UINTPTR_MAX - (bytes - 1)) return false;
  uintptr_t base = (uintptr_t)nw_board->bar;
  return at + bytes - 1 < base || at > base + nw_board->bar_len - 1;
}
int nw_mmio_copy_from(void *destination, const volatile void *address, size_t bytes) {
  if (!bytes) return g_pci_fault;
  int rc = nw_mmio_check(address, bytes);
  if (rc) return rc;
  if (!normal_span(destination, bytes)) return nw_io_fail(-EINVAL);
  for (size_t off = 0; off < bytes; off += 4) {
    u32 value = mmio_load_word((const volatile void *)((uintptr_t)address + off));
    memcpy((u8 *)destination + off, &value, sizeof value);
  }
  return 0;
}
int nw_mmio_copy_to(volatile void *address, const void *source, size_t bytes) {
  if (!bytes) return g_pci_fault;
  int rc = nw_mmio_check(address, bytes);
  if (rc) return rc;
  if (!normal_span(source, bytes)) return nw_io_fail(-EINVAL);
  for (size_t off = 0; off < bytes; off += 4) {
    u32 value;
    memcpy(&value, (const u8 *)source + off, sizeof value);
    mmio_store_word((volatile void *)((uintptr_t)address + off), value);
  }
  return 0;
}
int nw_mmio_fill(volatile void *address, int byte, size_t bytes) {
  if (!bytes) return g_pci_fault;
  int rc = nw_mmio_check(address, bytes);
  if (rc) return rc;
  const u32 value = (u8)byte * 0x01010101u;
  for (size_t off = 0; off < bytes; off += 4)
    mmio_store_word((volatile void *)((uintptr_t)address + off), value);
  return 0;
}
int nw_mmio_bhi_snapshot(struct nw_bhi_snapshot *snapshot) {
  if (!snapshot) return nw_io_fail(-EINVAL);
  memset(snapshot, 0, sizeof *snapshot);
  if (!nw_board || nw_mmio_check(nw_board->bar, 0x4c)) return nw_io_fail(-EFAULT);
  uintptr_t base = (uintptr_t)nw_board->bar;
  u32 bhi = 0;
  int rc = nw_mmio_read32((const volatile void *)(base + 0x28), &bhi);
  if (rc) return rc;
  // Validate the complete endpoint-supplied BHI footprint before following it.
  if ((bhi & 3) || bhi < 0x4c || bhi > nw_board->bar_len ||
      nw_board->bar_len - bhi < 0x40) return nw_io_fail(-EFAULT);
  struct nw_bhi_snapshot result = {0};
  u32 *fields[] = {&result.mhistatus, &result.mhictrl, &result.ee, &result.status,
                  &result.error, &result.debug[0], &result.debug[1], &result.debug[2]};
  const size_t offsets[] = {0x48, 0x38, (size_t)bhi+0x28u, (size_t)bhi+0x2cu, (size_t)bhi+0x30u,
                            (size_t)bhi+0x34u, (size_t)bhi+0x38u, (size_t)bhi+0x3cu};
  for (unsigned i = 0; i < sizeof offsets / sizeof offsets[0]; ++i) {
    rc = nw_mmio_read32((const volatile void *)(base + offsets[i]), fields[i]);
    if (rc) return rc;
  }
  *snapshot = result;
  return 0;
}

int lx_pci_read_config(struct pci_dev *d, int off, int size, u32 *v) {
  (void)d;
  if (!v) return -EINVAL;
  *v = 0;
  if (!nw_board || !nw_board->cfg_read) return -EINVAL;
  if (g_pci_fault) return g_pci_fault;
  int rc = nw_board->cfg_read(off, size, v);
  if (rc) { *v = 0; pci_fault(rc); }
  return rc;
}
int lx_pci_write_config(struct pci_dev *d, int off, int size, u32 v) {
  (void)d;
  if (!nw_board || !nw_board->cfg_write) return -EINVAL;
  if (g_pci_fault) return g_pci_fault;
  int rc = nw_board->cfg_write(off, size, v);
  if (rc) pci_fault(rc);
  return rc;
}
int pcie_capability_clear_and_set_word(struct pci_dev *d, int off, u16 clear, u16 set) {
  u32 v; int r = lx_pci_read_config(d, 0x80000000 | off, 2, &v); if (r) return r;
  v = (v & ~(u32)clear) | set; return lx_pci_write_config(d, 0x80000000 | off, 2, v); }
int pci_enable_device(struct pci_dev *d) { (void)d; return 0; }
void pci_disable_device(struct pci_dev *d) { (void)d; }
int pci_is_enabled(struct pci_dev *d) { (void)d; return 1; }
void pci_set_master(struct pci_dev *d) { (void)d; }
int pci_request_region(struct pci_dev *d, int bar, const char *n) { (void)d; (void)bar; (void)n; return 0; }
void pci_release_region(struct pci_dev *d, int bar) { (void)d; (void)bar; }
int pci_assign_resource(struct pci_dev *d, int bar) { (void)d; (void)bar; return 0; }
void *pci_iomap(struct pci_dev *d, int bar, unsigned long max) {
  (void)d;
  if (g_pci_fault || bar != 0 || !nw_board || ((uintptr_t)nw_board->bar & 3) ||
      !bar_span(nw_board->bar, max ? max : nw_board->bar_len)) return 0;
  return nw_board->bar;
}
void pci_iounmap(struct pci_dev *d, void *p) { (void)d; (void)p; }
unsigned long lx_pci_resource_len(struct pci_dev *d, int bar) { (void)d; return nw_board && bar == 0 ? nw_board->bar_len : 0; }
void *lx_ioremap(phys_addr_t pa, size_t n) {
  if (g_pci_fault || !nw_board || !nw_board->map_phys || !n || pa > UINT64_MAX - (n - 1)) return 0;
  void *mapped = nw_board->map_phys(pa, n);
  if (!bar_span(mapped, n)) { pci_fault(-EFAULT); return 0; }
  return mapped;
}

/* MSI: the board programs the endpoint's MSI capability and tells where a vector lands; vectors 0..n-1 become irq numbers base..base+n-1 */
static int cfg_checked(unsigned off, unsigned size, u32 value, u32 mask) {
  int rc = g_irq.board->cfg_write(off, size, value);
  u32 observed = 0;
  const int read_rc = g_irq.board->cfg_read(off, size, &observed);
  if (rc) return rc;
  if (read_rc) return read_rc;
  return ((observed ^ value) & mask) ? -EIO : 0;
}
static bool irq_disable(void) {
  // This owner reserved the capability with MSI disabled. A failed write can
  // still have applied; independent readback decides whether release is safe.
  const unsigned off = g_irq.capability + 2;
  (void)g_irq.board->cfg_write(off, 2, (g_irq.control >> 16) & ~1u);
  u32 observed = 0;
  return !g_irq.board->cfg_read(off, 2, &observed) && !(observed & 1u) &&
      !((observed ^ (g_irq.control >> 16)) & 0x18eu);
}
static void irq_release(void) {
  if (!g_irq.reserved || g_irq.releasing) return;
  g_irq.releasing = true;
  g_irq.published = false;
  g_irq.board->msi_release(&g_irq.lease);
  memset(g_msi, 0, sizeof g_msi);
  if (g_irq.device) { g_irq.device->nvec = 0; g_irq.device->msi_enabled = 0; g_irq.device->irq = 0; }
  memset(&g_irq, 0, sizeof g_irq);
}
int pci_alloc_irq_vectors(struct pci_dev *d, unsigned int minimum, unsigned int maximum, unsigned int flags) {
  if (!d || !nw_board || !nw_board->cfg_read || !nw_board->cfg_write ||
      !nw_board->msi_acquire || !nw_board->msi_release || !nw_board->io_fault ||
      !minimum || maximum < minimum || !(flags & PCI_IRQ_MSI)) return -EINVAL;
  if (g_pci_fault || g_irq.reserved || d->msi_enabled || d->nvec) return -EBUSY;
  unsigned cap = nw_board->msi_cap;
  if (cap < 0x40 || cap > 0xf4 || (cap & 3)) return -EINVAL;
  u32 ctl = 0;
  int rc = nw_board->cfg_read(cap, 4, &ctl);
  if (rc) { pci_fault(rc); return rc; }
  if ((ctl & 255u) != 5 || ((ctl >> 17) & 7u) > 5) return -EINVAL;
  if (ctl & (1u << 16)) return -EBUSY; // refuse an inherited MSI owner
  const bool is64 = (ctl & (1u << 23)) != 0;
  /* Per-vector masking needs an explicit mask owner, not an inherited mask
   * silently left set. Refuse it until that independent interface is wired. */
  if (ctl & (1u << 24)) return -EOPNOTSUPP;
  if (cap > (is64 ? 0xf0u : 0xf4u)) return -EINVAL;
  unsigned available = 1u << ((ctl >> 17) & 7u);
  if (maximum > available) maximum = available;
  if (maximum > 32) maximum = 32;
  unsigned count = 1;
  while (count <= maximum / 2) count <<= 1;
  if (count < minimum || maximum < minimum) return -ENOSPC;
  struct nw_msi_lease lease = {0};
  rc = nw_board->msi_acquire(minimum, count, &lease);
  if (rc) return rc;
  g_irq.board = nw_board; g_irq.device = d; g_irq.lease = lease;
  g_irq.control = ctl; g_irq.capability = cap; g_irq.reserved = true;
  if (!lease.count || (lease.count & (lease.count - 1)) || lease.count < minimum ||
      lease.count > count || lease.irq_base < 0 || lease.irq_base != nw_board->irq_base ||
      (unsigned)lease.irq_base > INT_MAX - (lease.count - 1) ||
      (lease.data & (lease.count - 1)) || lease.data > 0xffffu - (lease.count - 1) ||
      (lease.address_lo & 3u) || (!is64 && lease.address_hi)) {
    irq_release(); pci_fault(-EINVAL); return -EINVAL;
  }
  unsigned mme = 0; while ((1u << mme) < lease.count) mme++;
  u32 check = 0;
  rc = nw_board->cfg_read(cap, 4, &check);
  if (!rc && check != ctl) rc = -EBUSY;
  if (rc) { // no endpoint write; an outside actor may have changed ownership
    g_irq.quarantined = true;
    pci_fault(rc); return rc;
  }
  rc = cfg_checked(cap + 4, 4, lease.address_lo, ~0u);
  if (!rc && is64) rc = cfg_checked(cap + 8, 4, lease.address_hi, ~0u);
  if (!rc) rc = cfg_checked(cap + (is64 ? 12 : 8), 2, lease.data, 0xffffu);
  const u32 enabled = (((ctl >> 16) & ~0x71u) | (mme << 4) | 1u);
  if (!rc) rc = cfg_checked(cap + 2, 2, enabled, 0xffffu);
  if (rc) {
    if (irq_disable()) irq_release();
    else g_irq.quarantined = true;
    pci_fault(rc); return rc;
  }
  for (unsigned i = 0; i < lease.count; i++) {
    g_msi[i].msg.address_lo = lease.address_lo; g_msi[i].msg.address_hi = lease.address_hi;
    g_msi[i].msg.data = lease.data + i; g_msi[i].pci.msi_attrib.is_64 = is64;
  }
  g_irq.published = true;
  d->nvec = lease.count; d->msi_enabled = 1; d->irq = lease.irq_base;
  return lease.count;
}
void pci_free_irq_vectors(struct pci_dev *d) {
  if (!g_irq.reserved || g_irq.releasing || g_irq.quarantined || g_irq.device != d) return;
  if (!irq_disable()) { g_irq.quarantined = true; pci_fault(-EIO); return; }
  irq_release();
}
int pci_irq_vector(struct pci_dev *d, unsigned int nr) {
  if (g_pci_fault || !g_irq.published || d != g_irq.device || nr >= g_irq.lease.count) return -EINVAL;
  return g_irq.lease.irq_base + nr;
}
struct msi_desc *irq_get_msi_desc(unsigned int irq) {
  if (g_pci_fault || !g_irq.published || irq < (unsigned)g_irq.lease.irq_base ||
      irq - (unsigned)g_irq.lease.irq_base >= g_irq.lease.count) return 0;
  return &g_msi[irq - (unsigned)g_irq.lease.irq_base];
}

/* the driver is probed once, with the endpoint the board found */
static u32 sub_ctl_after;
int pci_register_driver(struct pci_driver *drv) {
  if (g_pci_fault || g_irq.reserved) return -EBUSY;
  g_drv = drv;
  memset(&g_dev, 0, sizeof g_dev);
  g_dev.vendor = 0x17cb; g_dev.device = nw_board->device_id; g_dev.dev.name = "wlan0pci"; g_dev.dev.dma_mask = 0xffffffffull;
  device_initialize(&g_dev.dev);
  g_dev.msi_cap = nw_board->msi_cap; g_dev.bus = &g_bus;
  { u32 sub = 0; if (!nw_board->cfg_read(0x2c, 4, &sub)) { g_dev.subsystem_vendor = sub & 0xffff; g_dev.subsystem_device = sub >> 16; } }   /* the board file is picked by these */
  /* Program PCIe Device Control Max Read Request Size (bits 14:12): default 512 B (code 2)
   * matching Linux PCIe bringup on SM8550 + WCN7850; board may override (e.g. wifi-mrrs=128). */
  {
    u32 mrrs_code = 2u; /* 512 bytes */
    switch (nw_board->pci_mrrs) {
    case 128:  mrrs_code = 0u; break;
    case 256:  mrrs_code = 1u; break;
    case 512:  mrrs_code = 2u; break;
    case 1024: mrrs_code = 3u; break;
    case 2048: mrrs_code = 4u; break;
    case 4096: mrrs_code = 5u; break;
    default:   mrrs_code = 2u; break;
    }
    u32 ctl = 0;
    if (!nw_board->cfg_read(0x80000008, 2, &ctl)) {
      nw_board->cfg_write(0x80000008, 2, (ctl & ~0x7000u) | (mrrs_code << 12));
      nw_board->cfg_read(0x80000008, 2, &sub_ctl_after);
      lx_log(6, "pci: device control %04x -> %04x", ctl, sub_ctl_after);
    }
  }
  for (const struct pci_device_id *id = drv->id_table; id && id->vendor; id++)
    if (id->device == g_dev.device) return drv->probe(&g_dev, id);
  return -ENODEV; }
void pci_unregister_driver(struct pci_driver *drv) { if (g_drv == drv) { drv->remove(&g_dev); g_drv = 0; } }
