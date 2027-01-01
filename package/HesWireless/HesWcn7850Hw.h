/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_WCN7850_HW_H
#define HES_WCN7850_HW_H

#include <stdint.h>

/* HES-W00 only. See docs/stage4c2-wifi-bt-design.md for DT paths and provenance. */
#define HES_WCN_VENDOR_ID              0x17cbU
#define HES_WCN_DEVICE_ID              0x1107U
#define HES_WCN_CLASS                  0x028000U
#define HES_WCN_EP_RID                 0x0100U

/* /soc/pcie@1c00000 reg-names, reg and ranges (CPU = bus for these windows). */
#define HES_WCN_PARF_BASE              UINT64_C(0x01c00000)
#define HES_WCN_PARF_SIZE              0x3000U
#define HES_WCN_PHY_BASE               UINT64_C(0x01c06000)
#define HES_WCN_PHY_SIZE               0x2000U
#define HES_WCN_DM_CORE_BASE           UINT64_C(0x400000000)
#define HES_WCN_DM_CORE_SIZE           0x10000000U
#define HES_WCN_ELBI_BASE              UINT64_C(0x400000f20)
#define HES_WCN_ELBI_SIZE              0xa8U
#define HES_WCN_IATU_BASE              UINT64_C(0x410000000)
#define HES_WCN_IATU_SIZE              0x1000U
#define HES_WCN_PCIE_SM_BASE           UINT64_C(0x01d07000)
#define HES_WCN_PCIE_SM_SIZE           0x7000U
#define HES_WCN_IO_BASE                UINT64_C(0x40200000)
#define HES_WCN_IO_SIZE                0x100000U
#define HES_WCN_MEM32_BASE             UINT64_C(0x40300000)
#define HES_WCN_MEM32_SIZE             0x03d00000U
#define HES_WCN_PREF64_BASE            UINT64_C(0x410100000)
#define HES_WCN_PREF64_SIZE            UINT64_C(0x2eff00000)
/* Full PHY aperture: the PCS block starts at +0x1000. The register
 * offsets 0x414/0x440 are PCS-relative, not PHY-base-relative. Provenance:
 * analysis/POWER_PHY_FIX_20270101.md. */
#define HES_WCN_PHY_PCS                0x1000U
#define HES_WCN_PHY_STATUS             (HES_WCN_PHY_PCS + 0x414U)
#define HES_WCN_PHY_STATUS_BIT         7U
#define HES_WCN_PHY_POWER_DOWN         (HES_WCN_PHY_PCS + 0x440U)
#define HES_WCN_PCIE_GEN_TARGET        3U
#define HES_WCN_GCC_BASE               UINT64_C(0x00100000)
#define HES_WCN_GCC_CORE_RESET         6U
#define HES_WCN_GCC_PHY_RESET          9U
#define HES_WCN_GCC_PHY_DOMAIN         1U

/* Android iomem capture, not DT assignments or reservations for another OS. */
#define HES_WCN_OBSERVED_EP_BASE       UINT64_C(0x40400000)
#define HES_WCN_OBSERVED_EP_SIZE       0x200000U

/* iommu-map / msi-map, PCIe QTB, cnss_pci_iommu_group0 and CNSS. */
#define HES_WCN_SMMU_BASE              UINT64_C(0x15000000)
#define HES_WCN_SMMU_SIZE              0x100000U
#define HES_WCN_QTB_BASE               UINT64_C(0x016cd000)
#define HES_WCN_QTB_SIZE               0x1000U
#define HES_WCN_QTB_IOVA_BITS          36U
#define HES_WCN_ITS_BASE               UINT64_C(0x17040000)
/* GICv3 ITS translation frame, GITS_TRANSLATER. This is a supported
 * target check, never a substitute for the ITS owner's resource grant. */
#define HES_WCN_MSI_TARGET             (HES_WCN_ITS_BASE + 0x10040U)
/* Attr0 Normal NC (arena), Attr1 Device-nGnRE (MSI doorbell only). */
#define HES_WCN_SMMU_MAIR0             0x0444U
#define HES_WCN_RC_SID                 0x1400U
#define HES_WCN_EP_SID                 0x1401U
#define HES_WCN_IOVA_BASE              UINT64_C(0x98000000)
#define HES_WCN_IOVA_SIZE              0x18010000U
#define HES_WCN_MSI_SIZE               0x1000U
#define HES_WCN_MSI_IOVA               (HES_WCN_IOVA_BASE + (HES_WCN_MSI_TARGET & 0xfffU))
#define HES_WCN_IPA_IOVA               UINT64_C(0xb0000000)
#define HES_WCN_IPA_SIZE               0x10000U
#define HES_WCN_POOL_SIZE              0x2000000U
#define HES_WCN_POOL_ALIGN             0x400000U

/* CanoeP GPIO tile, distinct from the controller's enclosing DT resource. */
#define HES_WCN_TLMM_BASE              UINT64_C(0x0f100000)
#define HES_WCN_TLMM_STRIDE            0x1000U
#define HES_WCN_GPIO_PERST             102U
#define HES_WCN_GPIO_CLKREQ            103U
#define HES_WCN_GPIO_WAKE              104U
#define HES_WCN_GPIO_WLAN_EN           16U
#define HES_WCN_GPIO_SW_CTRL           18U
#define HES_WCN_GPIO_WLAN_SW_CTRL      19U
#define HES_WCN_BT_RESET_PMIC_SID      9U
#define HES_WCN_BT_RESET_PMIC_GPIO     5U

/* hsuart0: qupv3_se18_4uart (QUP3 SE5). */
#define HES_WCN_QUP3_BASE              UINT64_C(0x019c0000)
#define HES_WCN_QUP3_SIZE              0x2000U
#define HES_WCN_QUP3_SID               0x04c3U
#define HES_WCN_QUP3_IOVA_BASE         UINT64_C(0x40000000)
#define HES_WCN_QUP3_IOVA_SIZE         0x10000000U
#define HES_WCN_BT_UART_BASE           UINT64_C(0x01994000)
#define HES_WCN_BT_UART_SIZE           0x4000U
#define HES_WCN_BT_UART_SPI            587U
#define HES_WCN_BT_UART_GCC_CLK        0x7cU
#define HES_WCN_BT_WAKE_BYTE           0xfdU
#define HES_WCN_GPIO_BT_CTS            24U
#define HES_WCN_GPIO_BT_RTS            25U
#define HES_WCN_GPIO_BT_TX             26U
#define HES_WCN_GPIO_BT_RX             27U

#endif
