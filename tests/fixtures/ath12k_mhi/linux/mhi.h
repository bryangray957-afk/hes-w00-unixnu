/* Minimal RAM MHI provider for the complete production nw_mhi.c TU. */
#ifndef HES_TEST_MHI_H
#define HES_TEST_MHI_H
#include "lx_os.h"
enum mhi_callback { MHI_CB_EE_MISSION_MODE, MHI_CB_SYS_ERROR, MHI_CB_FATAL_ERROR, MHI_CB_EE_RDDM };
#define MHI_DB_BRST_DISABLE 0
#define MHI_ER_CTRL 0
struct mhi_channel_config { unsigned num; const char *name; unsigned num_elements, event_ring, dir, ee_mask, doorbell; };
struct mhi_event_config { unsigned num_elements, irq_moderation_ms, irq, mode, data_type, priority; };
struct mhi_controller_config {
  unsigned max_channels, timeout_ms, buf_len, num_channels;
  const struct mhi_channel_config *ch_cfg;
  unsigned num_events; const struct mhi_event_config *event_cfg;
};
struct mhi_controller {
  struct device *cntrl_dev; void *regs; size_t reg_len;
  const u8 *fw_data; size_t fw_sz; int *irq; unsigned nr_irqs;
  u64 iova_start, iova_stop; unsigned sbl_size, seg_len; bool fbc_download;
  int (*runtime_get)(struct mhi_controller *);
  void (*runtime_put)(struct mhi_controller *);
  void (*status_cb)(struct mhi_controller *, enum mhi_callback);
  int (*read_reg)(struct mhi_controller *, void *, u32 *);
  void (*write_reg)(struct mhi_controller *, void *, u32);
};
struct mhi_controller *mhi_alloc_controller(void);
void mhi_free_controller(struct mhi_controller *c);
int mhi_register_controller(struct mhi_controller *c, const struct mhi_controller_config *config);
void mhi_unregister_controller(struct mhi_controller *c);
int mhi_prepare_for_power_up(struct mhi_controller *c);
int mhi_sync_power_up(struct mhi_controller *c);
void mhi_power_down(struct mhi_controller *c, bool graceful);
#endif
