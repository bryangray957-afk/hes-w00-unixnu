// SPDX-License-Identifier: BSD-2-Clause-Patent
// Compile the complete modified PCI TU; only platform/types use RAM fixtures.
#include <assert.h>
#include <stdio.h>
#include "../third_party/ath12k-owned-pci/src/nw_pci.c"

static struct {
  uint8_t config[256];
  unsigned ops, writes, acquire, release, faults;
  unsigned fail, fail2, corrupt, grant, cap;
  int acquire_error, bad_lease;
  bool after_write, second_after, released, owner, reenter, mutate;
  uintptr_t mapping;
} ram;
static struct nw_board board;
static struct pci_dev device;
static uint32_t words[64];

static u32 load(unsigned off, unsigned n) {
  u32 v = 0; assert(off + n <= sizeof ram.config);
  for (unsigned i = 0; i < n; ++i) v |= (u32)ram.config[off+i] << (8*i);
  return v;
}
static void save(unsigned off, unsigned n, u32 v) {
  assert(off + n <= sizeof ram.config);
  for (unsigned i = 0; i < n; ++i) ram.config[off+i] = (u8)(v >> (8*i));
}
static int cfg_read(int off, int n, u32 *v) {
  assert(n == 2 || n == 4); ++ram.ops;
  if (ram.ops == ram.fail || ram.ops == ram.fail2) return -EIO;
  *v = load((unsigned)off, (unsigned)n);
  if (ram.ops == ram.corrupt) *v ^= 1;
  return 0;
}
static int cfg_write(int off, int n, u32 v) {
  assert(ram.owner); assert(!ram.released);
  assert(n == 2 || n == 4); ++ram.ops; ++ram.writes;
  bool failed = ram.ops == ram.fail || ram.ops == ram.fail2;
  bool applied = ram.ops == ram.fail ? ram.after_write : ram.second_after;
  if (!failed || applied) save((unsigned)off, (unsigned)n, v);
  return failed ? -EIO : 0;
}
static int acquire(unsigned minimum, unsigned maximum, struct nw_msi_lease *l) {
  ++ram.acquire; assert(!ram.owner);
  assert(maximum && !(maximum & (maximum-1)) && maximum >= minimum);
  if (ram.acquire_error) return ram.acquire_error;
  ram.owner = true;
  if (ram.mutate) save(ram.cap, 4, load(ram.cap, 4) | (1u<<16));
  *l = (struct nw_msi_lease){0x1000, 0, 0x80, ram.grant ? ram.grant : maximum, 64, 123};
  switch (ram.bad_lease) {
    case 1: l->count = 0; break;
    case 2: l->count = 3; break;
    case 3: l->count = 64; break;
    case 4: l->irq_base = -1; break;
    case 5: l->irq_base = INT_MAX; break;
    case 6: l->data = 0x81; break;
    case 7: l->data = 0x10000; break;
    case 8: l->address_lo = 0x1001; break;
    case 9: l->address_hi = 1; break;
    case 10: l->irq_base = 65; break;
  }
  return 0;
}
static void release(const struct nw_msi_lease *l) {
  assert(l->cookie == 123 && ram.owner && !ram.released);
  assert(!(load(ram.cap + 2, 2) & 1));
  assert(nw_pci_resources_retained());
  ++ram.release;
  if (ram.reenter) {
    unsigned before = ram.ops; pci_free_irq_vectors(&device);
    assert(before == ram.ops);
    assert(pci_irq_vector(&device, 0) < 0 && !irq_get_msi_desc(64));
  }
  ram.released = true; ram.owner = false;
}
static void fault(int rc) { assert(rc < 0); ++ram.faults; }
static void *mapping(phys_addr_t pa, size_t n) {
  (void)pa; (void)n; return (void *)ram.mapping;
}
static void reset(bool is64) {
  // Each scenario models a separate process/boot; no production reset exists.
  memset(&ram, 0, sizeof ram); memset(&g_irq, 0, sizeof g_irq);
  memset(g_msi, 0, sizeof g_msi); memset(&device, 0, sizeof device);
  g_pci_fault = 0; g_drv = NULL;
  ram.cap = 0x50;
  board = (struct nw_board){.bar=words, .bar_len=sizeof words, .msi_cap=0x50, .irq_base=64,
    .cfg_read=cfg_read, .cfg_write=cfg_write, .map_phys=mapping,
    .msi_acquire=acquire, .msi_release=release, .io_fault=fault};
  nw_board = &board; ram.mapping = (uintptr_t)words;
  save(ram.cap, 4, 5u | (5u << 17) | (is64 ? 1u << 23 : 0));
}
static int allocate(unsigned minimum, unsigned maximum) {
  return pci_alloc_irq_vectors(&device, minimum, maximum, PCI_IRQ_MSI);
}
static void no_publication(void) {
  assert(!device.nvec && !device.msi_enabled);
  assert(pci_irq_vector(&device, 0) < 0 && !irq_get_msi_desc(64));
}
static void allocation_success(void) {
  for (unsigned wide = 0; wide < 2; ++wide) {
    for (unsigned max = 1; max <= 40; ++max) {
      reset(wide != 0); int n = allocate(1, max);
      assert(n > 0 && (unsigned)n <= max && n <= 32 && !(n & (n-1)));
      assert((unsigned)n == device.nvec && device.msi_enabled && ram.owner);
      assert((1u << ((load(ram.cap+2, 2) >> 4) & 7)) == (unsigned)n);
      for (int i = 0; i < n; ++i) {
        assert(pci_irq_vector(&device, (unsigned)i) == 64+i);
        struct msi_desc *m = irq_get_msi_desc(64+(unsigned)i);
        assert(m && m->msg.data == 0x80u+(unsigned)i);
        assert(m->pci.msi_attrib.is_64 == wide);
      }
      assert(pci_irq_vector(&device, (unsigned)n) < 0);
      assert(!irq_get_msi_desc(63) && !irq_get_msi_desc(64+(unsigned)n));
      unsigned ops = ram.ops; assert(allocate(1, 8) == -EBUSY && ram.ops == ops);
      ram.reenter = true; pci_free_irq_vectors(&device);
      assert(!nw_pci_resources_retained() && ram.release == 1 && !ram.owner);
      assert(!device.nvec && !device.msi_enabled && !device.irq);
      ops = ram.ops; pci_free_irq_vectors(&device); assert(ram.ops == ops);
    }
  }
  reset(true); ram.grant = 4; assert(allocate(2, 32) == 4); pci_free_irq_vectors(&device);
  reset(false); save(ram.cap, 4, 5u | (2u << 17));
  assert(allocate(1, 32) == 4); pci_free_irq_vectors(&device);
  reset(false); ram.cap=board.msi_cap=0xf4; save(ram.cap, 4, 5u | (5u<<17));
  assert(allocate(1, 2) == 2); pci_free_irq_vectors(&device);
  puts("PCI MSI: 83 allocation/capacity cases, publication, bounds and reentrant release passed");
}
static void reject_inputs(void) {
  reset(true); assert(allocate(0, 8) == -EINVAL); assert(allocate(4, 2) == -EINVAL);
  assert(pci_alloc_irq_vectors(&device, 1, 8, 4) == -EINVAL);
  assert(allocate(3, 3) == -ENOSPC && !ram.acquire && !ram.writes);
  for (unsigned i = 0; i < 4; ++i) {
    reset(true);
    if (i == 0) board.msi_acquire = NULL;
    if (i == 1) board.msi_release = NULL;
    if (i == 2) board.io_fault = NULL;
    if (i == 3) board.cfg_write = NULL;
    assert(allocate(1, 8) == -EINVAL && !ram.ops);
  }
  const unsigned caps[] = {0, 0x3c, 0x51, 0xf8};
  for (unsigned i=0; i<sizeof caps/sizeof caps[0]; ++i) {
    reset(true); board.msi_cap = (u16)caps[i];
    assert(allocate(1, 8) == -EINVAL && !ram.ops);
  }
  reset(true); save(ram.cap, 4, 4); assert(allocate(1, 8) == -EINVAL);
  reset(true); save(ram.cap, 4, 5u|(6u<<17)); assert(allocate(1, 8) == -EINVAL);
  reset(true); save(ram.cap, 4, load(ram.cap,4)|(1u<<16));
  assert(allocate(1, 8) == -EBUSY && !ram.acquire && !ram.writes);
  reset(true); save(ram.cap, 4, load(ram.cap,4)|(1u<<24));
  assert(allocate(1, 8) == -EOPNOTSUPP && !ram.acquire && !ram.writes);
  reset(true); ram.acquire_error=-ENOSPC;
  assert(allocate(1, 8) == -ENOSPC && !ram.owner && !ram.release && !ram.writes);
  for (int bad=1; bad<=10; ++bad) {
    reset(false); ram.bad_lease=bad; assert(allocate(1,8) == -EINVAL);
    no_publication(); assert(ram.release==1 && !ram.writes && !ram.owner);
  }
  puts("PCI MSI: missing owner, malformed capability/lease, inherited MSI and mask-owner refusals passed");
}
static void failure_matrix(void) {
  unsigned tested=0;
  for (unsigned wide=0; wide<2; ++wide) {
    reset(wide != 0); assert(allocate(1,8)==8); unsigned total=ram.ops;
    pci_free_irq_vectors(&device);
    for (unsigned op=1; op<=total; ++op) {
      for (unsigned after=0; after<2; ++after) {
        reset(wide != 0); ram.fail=op; ram.after_write=after != 0;
        assert(allocate(1,8)<0); no_publication();
        assert(ram.faults == 1);
        if (op==2) assert(ram.owner && nw_pci_resources_retained() && !ram.writes);
        else assert(!ram.owner && !nw_pci_resources_retained());
        unsigned before=ram.ops; assert(allocate(1,8)<0 && before==ram.ops);
        if (ram.owner) { pci_free_irq_vectors(&device); assert(before==ram.ops); }
        ++tested;
      }
      if (!(op%2)) {
        reset(wide != 0); ram.corrupt=op;
        assert(allocate(1,8) == (op==2 ? -EBUSY : -EIO));
        if (device.nvec) pci_free_irq_vectors(&device);
        ++tested;
      }
    }
  }
  printf("PCI MSI: %u allocation I/O failure/readback cases passed\n", tested);
}
static void uncertain_rollback(void) {
  for (unsigned first=9; first<=10; ++first) {
    for (unsigned second=11; second<=12; ++second) {
      reset(true); ram.fail=first; ram.after_write=true; ram.fail2=second;
      assert(allocate(1,8)<0); no_publication();
      assert(ram.owner && !ram.release && nw_pci_resources_retained());
      assert(ram.faults==1);
      unsigned before=ram.ops; pci_free_irq_vectors(&device);
      assert(before==ram.ops && !ram.release);
    }
  }
  reset(true); ram.mutate=true; assert(allocate(1,8)==-EBUSY);
  assert(ram.owner && !ram.writes && nw_pci_resources_retained());
  puts("PCI MSI: four rollback double-fault cases and foreign-owner race retain reservations");
}
static void free_matrix(void) {
  for (unsigned failure=1; failure<=2; ++failure) {
    for (unsigned after=0; after<2; ++after) {
      reset(true); assert(allocate(1,8)==8);
      struct pci_dev other={0}; unsigned before=ram.ops;
      pci_free_irq_vectors(&other); assert(before==ram.ops);
      ram.fail=ram.ops+failure; ram.after_write=after != 0;
      pci_free_irq_vectors(&device);
      if (failure==1 && after) {
        assert(!ram.owner && ram.release==1 && !nw_pci_resources_retained());
      } else {
        assert(ram.owner && !ram.release && nw_pci_resources_retained() && ram.faults==1);
        assert(pci_irq_vector(&device,0)<0 && !irq_get_msi_desc(64));
        before=ram.ops; pci_free_irq_vectors(&device);
        assert(before==ram.ops && ram.release==0);
      }
    }
  }
  puts("PCI MSI: uncertain disable retains ownership; confirmed disable releases once");
}
static void maps(void) {
  reset(true); board.map_phys=NULL; assert(!lx_ioremap(0x12345000,4096));
  assert(!pci_iomap(&device,1,0)); assert(!pci_iomap(&device,0,sizeof words+1));
  assert(pci_iomap(&device,0,0)==words);
  assert(!lx_pci_resource_len(&device,1));
  board.map_phys=mapping;
  assert(lx_ioremap(0x12345000,sizeof words)==words);
  ram.mapping=(uintptr_t)words+sizeof words-4;
  assert(lx_ioremap(0x12345000,4)==(void *)ram.mapping);
  assert(!lx_ioremap(0x12345000,5) && ram.faults==1);
  assert(!pci_iomap(&device,0,0));
  reset(true); assert(!lx_ioremap(UINT64_MAX-2,4)); assert(!lx_ioremap(0,0));
  board.bar=(void *)(UINTPTR_MAX-1); board.bar_len=8;
  assert(!pci_iomap(&device,0,0));
  reset(true); ram.mapping=0; assert(!lx_ioremap(0x12345000,4) && ram.faults==1);
  reset(true); board.bar=NULL; assert(!pci_iomap(&device,0,0));
  puts("PCI mapping: no physical-pointer fallback; complete virtual/physical span and overflow checks passed");
}
int main(void) {
  allocation_success(); reject_inputs(); failure_matrix(); uncertain_rollback(); free_matrix(); maps();
  puts("Complete Ath12k PCI TU host boundary regressions passed; no device or full Wi-Fi engine execution");
  return 0;
}
