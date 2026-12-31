/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * HES-W00 (SM8850P / CanoeP) SPMI PMIC Arbiter v7/v8 hardware map and
 * verified PMIC peripheral PPIDs from live fdt.dtb / /proc/iomem.
 */
#ifndef HES_SPMI_HW_H
#define HES_SPMI_HW_H

#include <stdint.h>

/* Core PMIC Arbiter MMIO windows (qcom,canoe-spmi-pmic-arb). */
#define HES_SPMI_CORE_BASE          0x0C400000ULL
#define HES_SPMI_CORE_SIZE          0x00003000ULL
#define HES_SPMI_CHNL_MAP_BASE      0x0C403000ULL
#define HES_SPMI_CHNL_MAP_SIZE      0x00008000ULL
#define HES_SPMI_OWNER0_BASE        0x0C42A000ULL
#define HES_SPMI_OWNER1_BASE        0x0C43B000ULL
#define HES_SPMI_OWNER_SIZE         0x00008000ULL
#define HES_SPMI_OBSRVR_BASE        0x0C4C0000ULL
#define HES_SPMI_OBSRVR_SIZE        0x00400000ULL
#define HES_SPMI_CHNLS_BASE         0x0C900000ULL
#define HES_SPMI_CHNLS_SIZE         0x00400000ULL

/* Core register offsets. */
#define HES_SPMI_CORE_VERSION       0x00U
#define HES_SPMI_CORE_BUS0_CNT      0x04U
#define HES_SPMI_CORE_BUS1_CNT      0x08U
#define HES_SPMI_CORE_CNT_MASK      0x1FFFU

/* Arbiter versions, APID limits, and per-APID strides. */
#define HES_SPMI_VER_V7_MIN         0x70000000U
#define HES_SPMI_VER_V8_MIN         0x80000000U
#define HES_SPMI_MAX_APIDS          8192U
#define HES_SPMI_LEGACY_APIDS       512U
#define HES_SPMI_PPID_MASK_V8       0x1FFFU
#define HES_SPMI_PPID_MASK_LEGACY   0x0FFFU
#define HES_SPMI_OBS_STRIDE_V8      0x20U
#define HES_SPMI_RW_STRIDE_V8       0x200U
#define HES_SPMI_STRIDE_LEGACY      0x1000U

/* Per-channel command/status/data offsets. */
#define HES_SPMI_REG_CMD            0x00U
#define HES_SPMI_REG_STATUS         0x08U
#define HES_SPMI_REG_WDATA0         0x10U
#define HES_SPMI_REG_RDATA0         0x18U

/* Status bits and extended opcodes. */
#define HES_SPMI_STATUS_DONE        0x01U
#define HES_SPMI_STATUS_ERR_MASK    0x0EU
#define HES_SPMI_OPC_EXT_WRITEL     0U
#define HES_SPMI_OPC_EXT_READL      1U
#define HES_SPMI_OWNER_EE0          0U
#define HES_SPMI_POLL_LIMIT         50000U

/* Common PMIC peripheral register offsets. */
#define HES_PMIC_REG_REV2           0x01U
#define HES_PMIC_REG_PERPH_TYPE     0x04U
#define HES_PMIC_REG_PERPH_SUBTYPE  0x05U
#define HES_PMIC_REG_STATUS1        0x08U
#define HES_PMIC_REG_INT_RT_STS     0x10U

/* Helper: pack SPMI slave ID and 16-bit peripheral offset into PPID. */
#define HES_SPMI_PPID(sid, periph)  ((((uint32_t)(sid)) << 8) | (((uint32_t)(periph)) >> 8))

/* Verified HES-W00 PMIC peripherals (live fdt.dtb). */
#define HES_SPMI_PON_BUS            0U
#define HES_SPMI_PON_PPID           0x013U /* pmk8850@0/pon_hlos@1300 */
#define HES_SPMI_PON_RT_KPDPWR      0x80U
#define HES_SPMI_PON_RT_RESIN       0x40U

#define HES_SPMI_SDAM71_BUS         0U
#define HES_SPMI_SDAM71_PPID        0x071U /* pmk8850@0/sdam@7100 */

#define HES_SPMI_FLASH_BUS          0U
#define HES_SPMI_FLASH_PPID         0x1EEU /* pmh0101@1/led-controller@ee00 */

#define HES_SPMI_FAN_PWM_BUS        0U
#define HES_SPMI_FAN_PWM_PPID       0x1EBU /* pmh0101@1/pwms@eb00 ch 3 */

#define HES_SPMI_FAN_PWM_GPIO_BUS   0U
#define HES_SPMI_FAN_PWM_GPIO_PPID  0x190U /* pmh0101@1/pinctrl@8800 gpio 9 */

#define HES_SPMI_FAN_FG_GPIO_BUS    0U
#define HES_SPMI_FAN_FG_GPIO_PPID   0x391U /* pmh0110@3/pinctrl@8800 gpio 10 */

#define HES_SPMI_FAN_PWR_GPIO_BUS   1U
#define HES_SPMI_FAN_PWR_GPIO_PPID  0x792U /* qcom,pmih010x@7/pinctrl@8800 gpio 11 */

/* PMIC GPIO LV/MV peripheral registers (PERPH_TYPE = 0x10). */
#define HES_PMIC_TYPE_GPIO          0x10U
#define HES_PMIC_GPIO_MODE_CTL      0x40U
#define HES_PMIC_GPIO_DIG_VIN_CTL   0x41U
#define HES_PMIC_GPIO_DIG_PULL_CTL  0x42U
#define HES_PMIC_GPIO_DIG_OUT_SRC   0x44U
#define HES_PMIC_GPIO_DIG_OUT_DRV   0x45U
#define HES_PMIC_GPIO_EN_CTL        0x46U
#define HES_PMIC_GPIO_PULL_NONE     5U
#define HES_PMIC_GPIO_MODE_OUT      1U
#define HES_PMIC_GPIO_OUT_HIGH      0x80U
#define HES_PMIC_GPIO_EN_MASTER     0x80U

/* PMIC LPG/PWM peripheral registers (PERPH_TYPE = 0x0B or 0x02). */
#define HES_PMIC_TYPE_LPG_0B        0x0BU
#define HES_PMIC_TYPE_LPG_02        0x02U
#define HES_PMIC_SUB_LPG_STD        0x0BU
#define HES_PMIC_SUB_LPG_HIRES      0x0CU
#define HES_PMIC_SUB_LPG_V2         0x11U
#define HES_PMIC_LPG_SIZE_CLK       0x41U
#define HES_PMIC_LPG_PREDIV_CLK     0x42U
#define HES_PMIC_PWM_TYPE_CFG       0x43U
#define HES_PMIC_PWM_VALUE_LSB      0x44U
#define HES_PMIC_PWM_VALUE_MSB      0x45U
#define HES_PMIC_PWM_ENABLE_CTL     0x46U
#define HES_PMIC_PWM_SYNC           0x47U
#define HES_PMIC_PWM_GLITCH_REMOVAL 0x20U
#define HES_PMIC_PWM_EN_BITS        0xC2U /* EN_LPG_OUT | EN_PWM_OUTPUT | PWM_SRC_SELECT */

#endif /* HES_SPMI_HW_H */
