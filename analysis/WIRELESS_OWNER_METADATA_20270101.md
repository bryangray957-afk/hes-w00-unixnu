<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# 原厂无线域与中断元数据

日期：2027-01-01（Asia/Taipei）。在已启动的MagicOS中仅读取标准sysfs、过滤后的/proc/interrupts和目录信息。Root及启动完成状态已核对；未切换无线、挂载文件系统、读取寄存器转储、写配置空间、修改驱动或重启。原始采集摘要见STOCK_WIRELESS_OWNER_METADATA_20270101.json，设备序列号未保存。

- 本轮原厂根端口IOMMU group 22的type为DMA，端点group 23为unmanaged。后者只是原厂报告的域类型，不能作为空闲、无主或XNU已取得独占权限的证明。group号也不得硬编码成跨系统资源标识。
- group 23的reserved_regions报告0..0x97ffffff及0xb0000000..0xffffffff为reserved；另报告0x08000000..0x080fffff为msi。它与现有数据arena的0x98000000起始边界相符，但不能证明实际页表、映射粒度或确切的MSI消息地址。
- 端点当时导出32个msi_irqs项。过滤的中断列表中，MHI使用MSI索引1、2；CE使用3..11，wlan_wake_irq使用13，DP组有14及更高索引。Linux IRQ329..360是本次运行的分配，不能作为XNU的中断号或GIC编程值。
- 本轮mount列表只见tracefs，未见debugfs；所列clk、arm-smmu、iommu和msm_pcie调试目录均不可用，未取得时钟读数。因此前次CLOCKS空输出不能解读成时钟关闭。

下一步owner仍需在XNU内建立独占资源管理、验证实际bank/ASID与固定页表、分配并编程MSI/ITS、配置端点启动和有界关闭。尤其不能直接复制原厂MSI索引、IRQ号或reserved_regions当成已建立的XNU映射。此次采集补充资源依据，没有完成Wi-Fi启动或联网。
