/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* HES-W00, CanoeP v2. Physical addresses only. See stage4c2-audio-haptics-design.md. */
#ifndef HES_AUDIO_HAPTICS_HW_H
#define HES_AUDIO_HAPTICS_HW_H

#include <stdint.h>

#define HES_AUDIO_TLMM_BASE          0x0F100000U
#define HES_AUDIO_SE_SIZE            0x4000U

/* QUP4 local SE3, global SE22. All I2C addresses are seven-bit. */
#define HES_AW_QUP_BASE              0x01AC0000U
#define HES_AW_SE_BASE               0x01A8C000U
#define HES_AW_BUS                   22U
#define HES_AW_BUS_HZ                1000000U
#define HES_AW_SDA_GPIO              121U
#define HES_AW_SCL_GPIO              84U
#define HES_AW_RIGHT_ADDR            0x5AU
#define HES_AW_RIGHT_RESET_GPIO      216U
#define HES_AW_RIGHT_IRQ_GPIO        99U
#define HES_AW_LEFT_ADDR             0x5BU
#define HES_AW_LEFT_RESET_GPIO       215U
#define HES_AW_LEFT_IRQ_GPIO         95U

/* DT inputs common to both actuators. The boost default is a ceiling only. */
#define HES_AW_F0_DECIHZ             1700U
#define HES_AW_F0_TOLERANCE_PCT      15U
#define HES_AW_BOOST_MAX_MV          8500U
#define HES_AW_VREF_MAX              0x0FU

/* Host planning policy. These bounds do not qualify an actuator for use. */
#define HES_AW_GAIN_MAX              0x20U
#define HES_AW_DURATION_MAX_MS       60U
#define HES_AW_RAM_MAX_PLAYS         4U
#define HES_AW_SAMPLE_RATE_HZ        24000U

/* I2C hub 0 SE4. Both PAs share the same lines. Never toggle them here. */
#define HES_FS_QUP_BASE              0x009C0000U
#define HES_FS_SE_BASE               0x00990000U
#define HES_FS_BUS                   24U
#define HES_FS_BUS_HZ                400000U
#define HES_FS_SDA_GPIO              72U
#define HES_FS_SCL_GPIO              73U
#define HES_FS_CH2_ADDR              0x50U
#define HES_FS_CH1_ADDR              0x51U
#define HES_FS_SDZ_GPIO              173U
#define HES_FS_INTZ_GPIO             175U

/* QUP1 SE3 is shared. The WCD I2C function is distinct from the SWR links. */
#define HES_WCD_QUP_BASE             0x00AC0000U
#define HES_WCD_SE_BASE              0x00A8C000U
#define HES_WCD_BUS                  3U
#define HES_WCD_ADDR                 0x0EU
#define HES_WCD_SDA_GPIO             44U
#define HES_WCD_SCL_GPIO             45U
#define HES_WCD_RESET_GPIO           161U
#define HES_WCD_SWR_RX_ID            UINT64_C(0xE01170224)
#define HES_WCD_SWR_TX_ID            UINT64_C(0xE01170223)
#define HES_WCD_SWR_RX_BASE          0x06AD0000U
#define HES_WCD_SWR_TX_BASE          0x07630000U
#define HES_LPASS_RX_BASE            0x06AC0000U
#define HES_LPASS_TX_BASE            0x06AE0000U
#define HES_LPASS_VA_BASE            0x07660000U
#define HES_LPASS_LPI_BASE           0x07760000U
#define HES_ADSP_RPROC_BASE          0x03000000U

/* SM8850P GCC CBCR halt_reg offsets (CLK_OFF = bit 31) for QUP4/HUB0/QUP1. */
#define HES_AUDIO_GCC_BASE           0x00100000U
#define HES_AUDIO_GCC_CLK_OFF        (1U << 31)
#define HES_AW_GCC_M_AHB_CBCR        0x23548U
#define HES_AW_GCC_S_AHB_CBCR        0x2354CU
#define HES_AW_GCC_CORE_CBCR         0x23550U
#define HES_AW_GCC_SE_CBCR           0xA93B8U
#define HES_FS_GCC_S_AHB_CBCR        0x23000U
#define HES_FS_GCC_CORE_CBCR         0x23004U
#define HES_FS_GCC_SE_CBCR           0x17074U
#define HES_WCD_GCC_M_AHB_CBCR       0x23140U
#define HES_WCD_GCC_S_AHB_CBCR       0x23144U
#define HES_WCD_GCC_CORE_CBCR        0x23148U
#define HES_WCD_GCC_SE_CBCR          0x18290U

#endif
