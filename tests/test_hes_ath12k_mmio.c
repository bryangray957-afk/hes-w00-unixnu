// SPDX-License-Identifier: BSD-2-Clause-Patent
// Complete PCI/MHI TUs with RAM platform types and the exact production wrappers.
#define main pci_regression_entry
#include "test_hes_ath12k_pci.c"
#undef main
#include <stdlib.h>
#include HES_TEST_MMIO_WRAPPERS
#include "../third_party/ath12k-owned-pci/src/nw_mhi.c"

void (*lx_mmio_trace)(volatile void *address, u32 value);
static unsigned trace_count, controller_count, allocated_buffers;
static unsigned alloc_fail;
static unsigned prepare_calls, sync_calls, init_mmio_calls;
static int register_error;
static void trace(volatile void *address, u32 value) {
  assert(*(volatile u32 *)address == value); ++trace_count;
}
struct mhi_controller *mhi_alloc_controller(void) {
  if (alloc_fail == 1) return NULL;
  struct mhi_controller *c=calloc(1,sizeof *c); assert(c); ++controller_count; return c;
}
void mhi_free_controller(struct mhi_controller *c) { assert(controller_count); --controller_count; free(c); }
void *lx_alloc(size_t bytes, int zero) {
  if (alloc_fail == 2) return NULL;
  void *p=zero ? calloc(1,bytes) : malloc(bytes); assert(p); ++allocated_buffers; return p;
}
void lx_free(void *p) { assert(allocated_buffers); --allocated_buffers; free(p); }
void lx_delay_ms(unsigned ms) { (void)ms; }
int mhi_init_mmio(struct mhi_controller *c) { (void)c; ++init_mmio_calls; return 0; }
int mhi_register_controller(struct mhi_controller *c, const struct mhi_controller_config *config) {
  assert(config->num_events==2 && config->num_channels==2 && c->nr_irqs==3);
  assert(c->read_reg && c->write_reg && c->status_cb);
  return register_error;
}
void mhi_unregister_controller(struct mhi_controller *c) { assert(c); }
int mhi_prepare_for_power_up(struct mhi_controller *c) { (void)c; ++prepare_calls; return 0; }
int mhi_sync_power_up(struct mhi_controller *c) { (void)c; ++sync_calls; return 0; }
void mhi_power_down(struct mhi_controller *c, bool graceful) { (void)c; (void)graceful; }

static void scalar_boundary(void) {
  unsigned cases=0;
  for (int offset=-8; offset<=(int)sizeof words+8; ++offset) {
    reset(true); memset(words,0x53,sizeof words);
    void *address=(void *)((uintptr_t)words+offset);
    bool valid=offset>=0 && offset<=(int)sizeof words-4 && !(offset&3);
    u32 value=0x11111111;
    assert((nw_mmio_read32(address,&value)==0)==valid);
    assert(value==(valid?0x53535353u:0u));
    if (!valid) {
      assert(nw_io_error()<0 && ram.faults==1);
      assert(nw_mmio_write32(words,0x12345678)<0 && words[0]==0x53535353u);
      assert(ram.faults==1);
    } else {
      assert(!nw_io_error() && !nw_mmio_write32(address,0x12345678));
      assert(*(u32 *)address==0x12345678);
    }
    ++cases;
  }
  reset(true); assert(nw_mmio_read32(words,NULL)==-EINVAL && ram.faults==1);
  reset(true); board.io_fault=NULL; assert(nw_mmio_write32(words,0)<0);
  reset(true); board.bar=(void *)(UINTPTR_MAX-1); board.bar_len=8;
  assert(nw_mmio_check((void *)(UINTPTR_MAX-3),4)<0);
  reset(true); lx_mmio_trace=trace; trace_count=0;
  writel(0xaabbccdd,words); assert(trace_count==1 && readl(words)==0xaabbccddu);
  writel(0,(void *)((uintptr_t)words+1));
  assert(trace_count==1 && readl(words)==UINT32_MAX && ram.faults==1);
  lx_mmio_trace=NULL;
  printf("Checked MMIO: %u scalar boundary cases, fault latching and real readl/writel wrappers passed\n",cases);
}
static void bulk_boundary(void) {
  unsigned cases=0;
  u8 out[sizeof words+9], input[sizeof words+9];
  for (unsigned i=0; i<sizeof input; ++i) input[i]=(u8)i;
  for (unsigned off=0; off<sizeof words+4; off+=4) {
    for (unsigned len=0; len<=sizeof words+4; len+=4) {
      reset(true); memset(words,0x35,sizeof words); memset(out,0xa5,sizeof out);
      void *address=(void *)((uintptr_t)words+off);
      bool valid=!len || (off<sizeof words && len<=sizeof words-off);
      int rc=nw_mmio_copy_from(out+1,address,len);
      assert((rc==0)==valid);
      if (!valid) {
        for (unsigned i=0; i<sizeof out; ++i) assert(out[i]==0xa5);
      } else if (len) {
        for (unsigned i=0; i<len; ++i) assert(out[i+1]==0x35);
        assert(out[0]==0xa5 && out[len+1]==0xa5);
      }
      reset(true); memset(words,0x35,sizeof words);
      rc=nw_mmio_copy_to(address,input+1,len); assert((rc==0)==valid);
      if (!valid) {
        for (unsigned i=0; i<sizeof words/4; ++i) assert(words[i]==0x35353535u);
      } else if (len) assert(!memcmp(address,input+1,len));
      ++cases;
    }
  }
  reset(true); memset_io(words,0x5a,sizeof words);
  for (unsigned i=0; i<sizeof words/4; ++i) assert(words[i]==0x5a5a5a5au);
  memcpy_fromio(out+1,words,sizeof words); assert(out[1]==0x5a);
  memcpy_toio(words,input+1,sizeof words); assert(!memcmp(words,input+1,sizeof words));
  reset(true); memset(words,0x35,sizeof words); assert(nw_mmio_copy_to(words,input,3)<0);
  assert(words[0]==0x35353535u);
  reset(true); assert(nw_mmio_copy_to(words,NULL,4)==-EINVAL);
  reset(true); assert(nw_mmio_copy_from(NULL,words,4)==-EINVAL);
  reset(true); assert(nw_mmio_copy_to(words,words+1,4)==-EINVAL);
  reset(true); assert(nw_mmio_copy_from(words+1,words,4)==-EINVAL);
  reset(true); assert(nw_mmio_copy_from((void *)(UINTPTR_MAX-1),words,4)==-EINVAL);
  reset(true); assert(nw_mmio_copy_to(words,(void *)(UINTPTR_MAX-1),4)==-EINVAL);
  printf("Checked MMIO: %u bulk ranges, unaligned RAM buffers, whole-span refusal and no device-byte fallback passed\n",cases);
}
static void bhi_diagnostics(void) {
  const u32 bad[]={0,4,0x48,0x4d,0xc4,0xfc,0x100,UINT32_MAX,0xfffffffcu};
  for (unsigned i=0; i<sizeof bad/sizeof bad[0]; ++i) {
    reset(true); memset(words,0,sizeof words); words[0x28/4]=bad[i];
    struct nw_bhi_snapshot out; memset(&out,0xa5,sizeof out);
    assert(nw_mmio_bhi_snapshot(&out)<0 && ram.faults==1);
    const struct nw_bhi_snapshot zero={0}; assert(!memcmp(&out,&zero,sizeof out));
  }
  for (unsigned bhi=0x4c; bhi<=0xc0; bhi+=4) {
    reset(true); for (unsigned i=0; i<sizeof words/4; ++i) words[i]=i;
    words[0x28/4]=bhi;
    struct nw_bhi_snapshot out; assert(!nw_mmio_bhi_snapshot(&out));
    assert(out.mhistatus==0x48/4 && out.mhictrl==0x38/4);
    assert(out.ee==(bhi+0x28)/4 && out.status==(bhi+0x2c)/4);
    assert(out.error==(bhi+0x30)/4 && out.debug[2]==(bhi+0x3c)/4);
  }
  reset(true); board.bar_len=0x28;
  struct nw_bhi_snapshot out; assert(nw_mmio_bhi_snapshot(&out)<0);
  puts("BHI diagnostics: complete fixed/relative footprints, invalid offsets and atomic output passed");
}
static void mhi_callbacks(void) {
  const u8 firmware[]={1,2,3,4};
  for (unsigned fail=0; fail<4; ++fail) {
    reset(true); struct nw_mhi n={0}; alloc_fail=fail<3?fail:0; register_error=fail==3?-EIO:0;
    int rc=nw_mhi_register(&n,words,sizeof words,64,UINT32_MAX,firmware,sizeof firmware);
    if (fail) assert(rc<0 && !n.c && !controller_count && !allocated_buffers);
    else {
      assert(!rc && n.c && n.c->irq[0]==64 && n.c->irq[2]==66);
      assert(nw_mhi_register(&n,words,sizeof words,64,UINT32_MAX,firmware,sizeof firmware)==-EBUSY);
      n.c->write_reg(n.c,words+63,0x12345678);
      u32 value=0; assert(!n.c->read_reg(n.c,words+63,&value) && value==0x12345678);
      n.c->regs=words+4; n.c->reg_len=16;
      assert(n.c->read_reg(n.c,words,&value)<0 && value==0 && ram.faults==1);
      n.c->write_reg(n.c,words+4,0xabcdef01); assert(words[4]!=0xabcdef01);
      // Full engine quarantine remains separate: this is RAM-only cleanup.
      nw_mhi_unregister(&n); assert(!n.c && !controller_count && !allocated_buffers);
    }
  }
  alloc_fail=0; register_error=0;
  for (unsigned which=0; which<4; ++which) {
    reset(true); struct mhi_controller c={.regs=words,.reg_len=sizeof words}; u32 out=123;
    if (which==0) c.regs=NULL;
    if (which==1) c.reg_len=0;
    if (which==2) c.reg_len=sizeof words+4;
    void *address=which==3?(void *)((uintptr_t)words+1):words;
    assert(op_read_reg(&c,address,&out)<0 && out==0 && ram.faults==1);
  }
  reset(true); u32 value=1; assert(op_read_reg(NULL,words,&value)<0 && !value);
  prepare_calls=0; sync_calls=0; init_mmio_calls=0;
  reset(true);
  struct nw_mhi unreg={0};
  assert(nw_mhi_power_up(NULL)==-EINVAL);
  assert(nw_mhi_power_up(&unreg)==-EINVAL);
  nw_mhi_power_down(NULL);
  nw_mhi_unregister(NULL);
  nw_mhi_pre_load(NULL);
  assert(!prepare_calls && !sync_calls && !init_mmio_calls);
  assert(nw_mhi_register(&unreg,words,0,64,UINT32_MAX,firmware,sizeof firmware)<0);
  reset(true); assert(nw_mhi_register(&unreg,(void *)((uintptr_t)words+1),16,64,UINT32_MAX,firmware,sizeof firmware)<0);
  reset(true); assert(nw_mhi_register(&unreg,words+60,32,64,UINT32_MAX,firmware,sizeof firmware)<0);
  reset(true); assert(nw_mhi_register(&unreg,words,sizeof words,(u32)INT_MAX,UINT32_MAX,firmware,sizeof firmware)==-EINVAL);
  reset(true); assert(!nw_mhi_register(&unreg,words,sizeof words,64,UINT32_MAX,firmware,sizeof firmware));
  assert(nw_io_fail(-EIO)==-EIO);
  assert(nw_mhi_power_up(&unreg)==-EIO);
  nw_mhi_pre_load(unreg.c);
  assert(!prepare_calls && !sync_calls && !init_mmio_calls);
  nw_mhi_unregister(&unreg);
  assert(!unreg.c && !controller_count && !allocated_buffers);
  puts("MHI actual TU: bounded callbacks, error propagation and registration allocation cleanup passed");
}
int main(void) {
  scalar_boundary(); bulk_boundary(); bhi_diagnostics(); mhi_callbacks();
  puts("Checked Ath12k MMIO/MHI host regressions passed; RAM callbacks only, no firmware execution or device action");
  return 0;
}
