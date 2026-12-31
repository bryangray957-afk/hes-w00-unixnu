/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_POWER_HW_H
#define HES_POWER_HW_H

#include <stdint.h>

/* HES-W00 live FDT. Phandles identify nodes in this capture only. */
#define HES_SOCCP_BASE                0xA3380000U
#define HES_SOCCP_REMOTE_PID          19U
#define HES_SOCCP_IPCC_BASE           0x01106000U
#define HES_SOCCP_IPCC_CLIENT         13U
#define HES_SOCCP_IPCC_SIGNAL         0U
#define HES_PMIC_GLINK_CHANNEL        "PMIC_RTR_SOCCP_APPS"

struct hes_tsens_bank {
	uint32_t tm_base;
	uint32_t srot_base;
	uint16_t phandle;
	uint8_t sensors;
};

#define HES_TSENS_BANK_COUNT          7U
#define HES_TSENS_SENSOR_COUNT        55U
#define HES_TSENS_REGION_SIZE         0x1FFU

static const struct hes_tsens_bank hes_tsens_banks[HES_TSENS_BANK_COUNT] = {
	{ 0x0C229000U, 0x0C222000U, 0x0C2U,  5U },
	{ 0x0C22A000U, 0x0C223000U, 0x0CFU, 12U },
	{ 0x0C22B000U, 0x0C224000U, 0x0ECU,  7U },
	{ 0x0C22C000U, 0x0C225000U, 0x0F5U,  4U },
	{ 0x0C22D000U, 0x0C226000U, 0x0FEU,  8U },
	{ 0x0C22E000U, 0x0C227000U, 0x0FFU, 12U },
	{ 0x0C22F000U, 0x0C228000U, 0x10EU,  7U }
};

/* Generic TSENS v2 interpretation, pending read-only board correlation. */
#define HES_TSENS_STATUS_OFFSET       0xA0U
#define HES_TSENS_STATUS_STRIDE       4U
#define HES_TSENS_TRDY_OFFSET         0xE4U
#define HES_TSENS_VALID               (1U << 21)
#define HES_TSENS_MAX_STATUS          (1U << 20)
#define HES_TSENS_CRITICAL_STATUS     (1U << 19)
#define HES_TSENS_MIN_STATUS          (1U << 16)
#define HES_TSENS_CODE_MASK           0xFFFU

/* PMIC GPIO numbers are local to each SPMI device. No TLMM pins here. */
#define HES_SPMI_ARB_BASE             0x0C400000U
#define HES_SPMI0_CFG_BASE            0x0C426000U
#define HES_SPMI1_CFG_BASE            0x0C437000U
#define HES_PMIC_GPIO_REG             0x8800U
#define HES_FAN_PWM_PHANDLE           0x80EU
#define HES_FAN_PWM_BUS               0U
#define HES_FAN_PWM_PPID              0x1EBU  /* PMH0101 pwms@eb00, SPMI0 */
#define HES_FAN_PWM_CHANNEL           3U
#define HES_FAN_PWM_PERIOD_NS         40000U
#define HES_FAN_PWM_GPIO_CONTROLLER   0x507U  /* PMH0101, SPMI0 */
#define HES_FAN_PWM_GPIO_BUS          0U
#define HES_FAN_PWM_GPIO_PPID         0x190U  /* PMH0101 pinctrl@8800 gpio9 */
#define HES_FAN_PWM_SID               1U
#define HES_FAN_PWM_GPIO              9U
#define HES_FAN_POWER_GPIO_CONTROLLER 0x527U  /* PMIH010X, SPMI1 */
#define HES_FAN_PWR_GPIO_BUS          1U
#define HES_FAN_PWR_GPIO_PPID         0x792U  /* PMIH010X pinctrl@8800 gpio11 */
#define HES_FAN_POWER_SID             7U
#define HES_FAN_POWER_GPIO            11U
#define HES_FAN_FG_GPIO_CONTROLLER    0x516U  /* PMH0110, SPMI0 */
#define HES_FAN_FG_GPIO_BUS           0U
#define HES_FAN_FG_GPIO_PPID          0x391U  /* PMH0110 pinctrl@8800 gpio10 */
#define HES_FAN_FG_SID                3U
#define HES_FAN_FG_GPIO               10U
#define HES_FAN_FG_IRQ_PARENT         0x75U
#define HES_FAN_RPM_LOWER_BOUND       5300U
#define HES_FAN_RPM_UPPER_BOUND       20000U
#define HES_FAN_MIN_RPM               5800U
#define HES_FAN_MAX_RPM               13000U
#define HES_FAN_DETECT_RPM            7000U
#define HES_FAN_ERR_MARGIN            250U
#define HES_FAN_DT_MIN_PWM            20U

/* Proposed host policy, not calibrated board limits. See stage4c2 design. */
#define HES_TSENS_MIN_MC              (-40000)
#define HES_TSENS_MAX_MC              150000
#define HES_FAN_OFF_MC                40000
#define HES_FAN_ON_MC                 45000
#define HES_FAN_FULL_MC               75000
#define HES_FAN_STALE_MS              1000U
#define HES_FAN_PWM_MIN_PCT           HES_FAN_DT_MIN_PWM
#define HES_FAN_PWM_MAX_PCT           100U
#define HES_FAN_FALLBACK_PCT          HES_FAN_PWM_MAX_PCT

#endif
