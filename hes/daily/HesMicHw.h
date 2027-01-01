// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
extern "C" {
int hes_mic_hw_prepare(void);
int hes_mic_hw_start_dec(void);
void hes_mic_hw_hpf_settle(void);
void hes_mic_hw_set_mute(int muted);
bool hes_mic_hw_stop(void);
void hes_mic_hw_lost(void);
}
