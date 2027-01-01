<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# 原厂备份中的无线固件与本地候选包

2027-01-01。使用用户直接提供的 TMFXTool_readback_20261114005659.zip（10,977,309,749 字节，207 项）。只读访问原件，流式读取 super，仅保存相关分区；所选 ZIP 成员的 CRC、六份 LP 元数据校验及 A/B 对应物理范围一致性均通过。没有运行备份内的脚本，没有刷写、重启、风扇实验或寄存器访问。固件、分区、模块、NVM 原件与派生副本全部留在 Git 忽略的本地 build 目录；本证据不含 NVM 地址、身份或其摘要。所检查属性不足以确认备份与参考仓库的 .117 固件版本相同。

m3.bin 并非本备份中的实际文件名。对原厂 cnss2.ko 的只读重定位和分支复核确认：本机先前观测的 17cb:1107 落在对应选择分支；cnss_pci_load_m3 使用 phy_ucode.elf，在同一修订字段为 2 时使用 phy_ucode20.elf；cnss_pci_update_fw_name 用相同字段成对选择 amss.bin/amss20.bin。函数、分支及字符串偏移保存于配套 JSON；不是仅凭相似文件名重命名。当前没有该修订字段的实机观测，两个候选均未设为默认。

| 本地候选条件 | amss.bin 槽 | m3.bin 槽 | bdwlan.elf 槽 |
| --- | --- | --- | --- |
| 原厂选择字段不等于 2 | 原始 amss.bin | 原始 phy_ucode.elf | 原始 hes_w00_bdwlan.elf |
| 原厂选择字段等于 2 | 原始 amss20.bin | 原始 phy_ucode20.elf | 原始 hes_w00_bdwlan.elf |

两包另含未修改的 hmtbtfw20.tlv（280,368 字节，download_mode=3）。每包 19 项；独立解包确认原 addon 的 15 项，包括 GPU/触控及库，模式、原始长度和压缩内容全部不变，四个新增槽与原厂内容摘要一致。未更改 #47 启动包或生成新 EFI。两组 AMSS、M3、两份 BDF 和蓝牙 patch 经当前生产 StageProto/Fw/BtFw 编解码器及 GCC ASan/UBSan 实际解析通过；BDF 的当前检查仅是长度边界，文件名和接受结果不能替代板型、校准、file_id 或 owner 核验。

四份原厂 hmtnv20.bin/.b21/.b2e/.b39 的 tag 边界完整，但 tag 27 的首字节均为 1，要求控制器深度睡眠；当前 UART 传输尚无相应恢复机制，因此生产解析器全部拒绝，拒绝策略未放宽。另行保存四个离线常醒候选，每份仅清除 tag 27 首字节 bit 0，一个字节不同；全部通过同一生产解析器和 patch+NVM setup_init。原件不变，未选择板型、未纳入 addon、未向控制器发送。参考仓库使用 .b2e 不能替代本机 board-ID 和 UART 生命周期的验证。

打包修复 c08e2a1 的检查 #113/#114 均成功，两份实际作业日志及四项独立解包回归已核对，证据附在 JSON。完整内核 #50 另已通过归档、双 manifest、内核摘要和 37 个强符号核验，见 BUILD_50_CI_20270101.md/json。

这些结果仅完成固件取得、格式兼容性和本地候选准备。真实 owner、ITS/MSI/PCIe/GCC/BHI 启动、WMI/HTT 联网、蓝牙 HCI 仍缺，Stage.output 仍为空。平板保持独立 #47 macOS，全部 13 项日用目标继续 active。
