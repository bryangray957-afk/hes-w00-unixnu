/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_CAMERA_HW_H
#define HES_CAMERA_HW_H

/* Values marked [board] come from the HES-W00 stage 4C.2 hardware brief.
 * Values marked [soc] come from package/BaldurHardware.h, which describes a
 * different SM8850P board, and still need correlation with a HES-W00 DTB. */

#define HES_TLMM_BASE                 0x0F100000U /* [board] */
#define HES_TLMM_PIN_STRIDE           0x1000U
#define HES_TLMM_PIN_CTL              0x0U
#define HES_TLMM_PIN_IO               0x4U

#define HES_CAMCC_BASE                0x0956D000U /* [dtb: vendor_boot_dtb_7.dtb] */
#define HES_CAMCC_SIZE                0x00080000U /* [soc] */
#define HES_CAM_CCI0_BASE             0x0941B000U /* [dtb] */
#define HES_CAM_CCI0_SIZE             0x1000U     /* [dtb] */
#define HES_CAM_CSIPHY1_BASE          0x09525000U /* [dtb] rear */
#define HES_CAM_CSIPHY4_BASE          0x0952B000U /* [dtb] front */
#define HES_CAM_SE8_BASE              0x00880000U /* [dtb] */
#define HES_CAM_SE8_SIZE              0x4000U
#define HES_GCC_BASE                  0x00100000U /* [dtb: vendor_boot_dtb_7.dtb] */
/* Covers every GCC offset this port uses, not the full controller. */
#define HES_GCC_PROBE_SIZE            0x00080000U

/* Rear: cam-sensor0 [board] */
#define HES_CAM_REAR_CCI_MASTER       1U
#define HES_CAM_REAR_ADDR             0x36U
#define HES_CAM_REAR_RESET_GPIO       106U
#define HES_CAM_REAR_SDA_GPIO         111U
#define HES_CAM_REAR_SCL_GPIO         112U

/* Front: cam-sensor1 [board]. The SE8 pad numbers are not known here. */
#define HES_CAM_FRONT_ADDR            0x36U
#define HES_CAM_FRONT_RESET_GPIO      7U

/* PMH0101 flash: SPMI0, SID 1, peripheral 0xEE00 [board].
 * PPID = SID << 8 | peripheral >> 8, as in the other SPMI users. */
#define HES_FLASH_SPMI_BUS            0U
#define HES_FLASH_SID                 1U
#define HES_FLASH_PERIPH              0xEE00U
#define HES_FLASH_PPID                ((HES_FLASH_SID << 8) | (HES_FLASH_PERIPH >> 8))

/* DT channels count from 1; the masks here count from bit 0. */
#define HES_FLASH_LED0_CHANNELS       0x9U /* 1+4 */
#define HES_FLASH_LED1_CHANNELS       0x6U /* 2+3 */
#define HES_FLASH_LED2_CHANNELS       0xFU /* 1..4 */

#endif
