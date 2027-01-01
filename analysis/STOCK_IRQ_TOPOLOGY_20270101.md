<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# 原系统 ITS 与无线消息编号核对

2027-01-01（Asia/Taipei）。平板保持 MagicOS、启动完成且 Root 可用。本轮只读取有限的 IRQ sysfs 与设备树属性；未挂载 debugfs、访问寄存器、改变中断配置、重启或运行风扇实验。原始摘要、时间、十六进制属性及解码结果见同名 JSON。

GIC 节点子地址/大小均为一个 cell，ranges 为空；其 ITS 子节点 compatible 为 arm,gic-v3-its，reg 解码为 0x17040000、长度0x20000，与项目 ITS 常量一致。PCIe msi-map 将 RID 0x0000 映射到该 ITS 的0x1400、RID 0x0100 映射到0x1401，各覆盖一个 RID。按 Linux v6.12 PCI MSI 绑定定义解码，端点0000:01:00.0的 ITS DeviceID 为0x1401。这里只核对设备树描述，不能据此宣称 macOS 已获得 ITS、流或上下文所有权。

原系统 sysfs 列出32个已分配 MSI，Linux IRQ329..360 对应该设备域 hwirq0..31；编号0用于bhi、1/2用于mhi、13用于wlan_wake_irq，其余包含CE和数据面。这里的域内 hwirq 是事件编号；现有接口没有提供父 GIC LPI INTID。不能把 IRQ330 或 hwirq1 当作 CPU 的 GIC INTID 注册，也不能假设0x1401同时证明SMMU流已获授权。

debugfs 的 IRQ 父域信息仍不可读；没有得到物理 MSI 写入目标、LPI属性/待决表或ITS命令队列状态。原系统 IOMMU 的 MSI 保留窗口（见此前 STOCK_WIRELESS_OWNER_METADATA_20270101.json）也不等于该物理目标。本轮不填入猜测地址，不启用设备。下一步仍需真正管理ITS资源、分配LPI并建立MSI稀疏映射，再接入现有CPU软件路由和无线owner。
