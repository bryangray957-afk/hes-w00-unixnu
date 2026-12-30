/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_USB_HOST_HW_H
#define HES_USB_HOST_HW_H

/* HES-W00 live fdt.dtb. Addresses and lengths are bytes. No MMIO accessors. */
#define HES_USB_WRAPPER_BASE         0x0A600000u
#define HES_USB_WRAPPER_BYTES        0x00100000u
#define HES_USB_TCSR_DYN             0x01FC6000u
#define HES_DWC3_BASE                HES_USB_WRAPPER_BASE
#define HES_DWC3_BYTES               0xD93Cu
#define HES_USB_SMMU_BASE            0x15000000u
#define HES_USB_SMMU_BYTES           0x00100000u
#define HES_USB_SID                  0x40u
#define HES_USB_CORE_SPI             133u
#define HES_USB_POWER_SPI            130u
#define HES_USB_DP_PDC               14u
#define HES_USB_DM_PDC               15u
#define HES_USB_SS_PDC               17u
#define HES_USB_HC_INTERRUPTERS      3u
#define HES_USB_IMOD_NS              4000u

#define HES_EUSB2_BASE               0x088E3000u
#define HES_EUSB2_BYTES              0x29Cu
#define HES_EUSB2_EUD_ENABLE         0x088E2000u
#define HES_EUSB2_EUD_DETECT         0x0C278000u
#define HES_EUSB2_REPEATER_USID      7u
#define HES_EUSB2_REPEATER_REG       0xFD00u /* SPMI peripheral, not a PA */
#define HES_QMP_BASE                 0x088E8000u
#define HES_QMP_BYTES                0x3000u
#define HES_QMP_INIT_PAIRS           166u
#define HES_USB_PORTSELECT_GPIO      60u
#define HES_USB_GLINK_CHANNEL        "PMIC_RTR_SOCCP_APPS"
#define HES_USB_SOCCP_PID            0x13u

/* Provider-local indices, not register offsets. */
#define HES_USB_GCC_BASE             0x00100000u
#define HES_USB_GCC_PD               4u
#define HES_QMP_GCC_PD               5u
#define HES_USB_GCC_CORE_RESET       0x1Au
#define HES_EUSB2_GCC_PHY_RESET      0x15u
#define HES_QMP_GCC_GLOBAL_RESET     0x1Bu
#define HES_QMP_GCC_PHY_RESET        0x1Du
#define HES_USB_GCC_CORE             0xADu
#define HES_USB_GCC_IFACE            0x0Bu
#define HES_USB_GCC_BUS_AGGR         0x03u
#define HES_USB_GCC_UTMI             0xAFu
#define HES_USB_GCC_SLEEP            0xB2u
#define HES_EUSB2_RPMH_REF_SRC       0x1Bu
#define HES_EUSB2_TCSR_REF           2u
#define HES_QMP_GCC_AUX              0xB3u
#define HES_QMP_GCC_COM_AUX          0xB5u
#define HES_QMP_GCC_PIPE             0xB6u
#define HES_QMP_GCC_PIPE_MUX         0xB7u
#define HES_QMP_RPMH_REF_SRC         0u
#define HES_QMP_TCSR_REF             3u

/* IP register definitions below are relative to HES_DWC3_BASE. */
#define HES_DWC3_GCTL                0xC110u
#define HES_DWC3_GSNPSID             0xC120u
#define HES_DWC3_GUCTL               0xC12Cu
#define HES_DWC3_GHWPARAMS0          0xC140u
#define HES_DWC3_VER_NUMBER          0xC1A0u
#define HES_DWC3_GUSB2PHYCFG0        0xC200u
#define HES_DWC3_GUSB3PIPECTL0       0xC2C0u
#define HES_DWC3_GRXFSIZ0            0xC380u /* GRXFIFOSIZ(0) */
#define HES_GCTL_PRTCAPDIR           (3u << 12)
#define HES_GCTL_HOST                (1u << 12)
#define HES_GCTL_CORESOFTRESET       (1u << 11)
#define HES_GCTL_DSBLCLKGTNG         (1u << 0)
#define HES_GUCTL_REFCLKPER          (0x3FFu << 22)
#define HES_GUCTL_SPRSCTRLTRANSEN    (1u << 17)
#define HES_USB2_SUSPHY              (1u << 6)
#define HES_USB3_SUSPHY              (1u << 17)
#define HES_PHY_SOFTRESET            (1u << 31)

/* xHCI 1.x capability block and offsets relative to the operational base. */
#define HES_XHCI_BYTES               0x8000u
#define HES_XHCI_CAPLENGTH           0x00u
#define HES_XHCI_HCSPARAMS1          0x04u
#define HES_XHCI_HCSPARAMS2          0x08u
#define HES_XHCI_HCSPARAMS3          0x0Cu
#define HES_XHCI_HCCPARAMS1          0x10u
#define HES_XHCI_DBOFF               0x14u
#define HES_XHCI_RTSOFF              0x18u
#define HES_XHCI_HCCPARAMS2          0x1Cu
#define HES_XHCI_USBCMD              0x00u
#define HES_XHCI_USBSTS              0x04u
#define HES_XHCI_PAGESIZE            0x08u
#define HES_XHCI_DNCTRL              0x14u
#define HES_XHCI_CRCR                0x18u
#define HES_XHCI_DCBAAP              0x30u
#define HES_XHCI_CONFIG              0x38u
#define HES_XHCI_PORTSC1             0x400u
#define HES_XHCI_PORT_STRIDE         0x10u

#define HES_PORT_CCS                 (1u << 0)
#define HES_PORT_PED                 (1u << 1)
#define HES_PORT_OCA                 (1u << 3)
#define HES_PORT_PR                  (1u << 4)
#define HES_PORT_PP                  (1u << 9)
#define HES_PORT_LWS                 (1u << 16)
#define HES_PORT_CSC                 (1u << 17)
#define HES_PORT_PEC                 (1u << 18)
#define HES_PORT_WRC                 (1u << 19)
#define HES_PORT_OCC                 (1u << 20)
#define HES_PORT_PRC                 (1u << 21)
#define HES_PORT_PLC                 (1u << 22)
#define HES_PORT_CEC                 (1u << 23)
#define HES_PORT_CHANGES             (0x7Fu << 17)
#define HES_PORT_WPR                 (1u << 31)

#endif
