<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# 无线 MSI 专用页映射

2027-01-01（Asia/Taipei）。#45 已修复 CPU 的 LPI 软件分发，但此前 Stage 页表仅覆盖数据 arena，未映射 PCI MSI 写入目标。本轮将一个稀疏 MSI 页接入生产页表生成和 Stage 交接；不建立或启用 ITS/LPI、PCI MSI，也没有实际 owner 的绑定调用。

采用 Linux v6.12 原始定义核对 GITS_TRANSLATER 在 ITS 基址加 0x10040，而不是翻译帧起点加 0x10000。结合已核对的本机 ITS 基址，支持的门铃地址为 0x17050040。页表将其所在的 0x17050000 页映射到 0x98000000 页，保留 0x40 偏移，供后续真实 owner 使用的完整 MSI IOVA 为 0x98000040。此常量只限制支持范围，不证明平台拥有该物理目标。原系统 IOMMU 的保留窗口和 Linux IRQ/设备事件编号均未用于推测目标或 LPI。

实际 owner 必须先保留 ITS/LPI 资源，再在 bind 时提供物理目标；没有自动默认值或启动参数入口。Stage 复制目标，并在同一锁内读取已发布的 Wi-Fi owner。未提供目标时可以保留 BT-only 交接，但 Wi-Fi 不读取固件、不分配 DMA 池；错误目标在绑定前拒绝。claim 在调用 owner 前再次核对目标和完整 IOVA，owner 的 reserve 仍须验证真实资源及页表。外部修改原始 owner 结构不会替换已复制目标。

数据页继续 Attr0 Normal NC，专用 MSI 页使用 Attr1 Device-nGnRE；对应独占 SMMU context 的 MAIR0 改为 0x0444。页表存储和表遍历仍为 Normal NC/Outer Shareable，所有叶项均禁止执行。S1 AP 不能表达仅写权限，此页为 RW，不宣称实现写入限定。页表函数不创建 CPU 别名或访问寄存器。专用页可与数据区共享一个 L3，也可单独占一个 L3，二者之间的空洞保持无效；物理数据池、表池与 MSI 页不得重叠，校验失败不改变输出或存储。

148 组独立完整页表遍历覆盖无 MSI/有 MSI、L3 共用/分离、大小与地址边界及大空洞；16384 项长度规划检查不代替构建遍历。21 组生产 Stage 主机测试覆盖既有生命周期、无目标不分配、错误目标、复制后不可替换、claim 前映射不匹配和失败时保留双池。GCC/G++ ASan/UBSan、Clang O2 页表检查、完整无线协议/传输和 CPU 中断回归通过。Clang 本机缺少 sanitizer runtime，Clang 检查未使用 sanitizer；不得混称 Clang ASan 通过。来源摘要、LF 源码哈希与执行日志见 WIRELESS_MSI_LOCAL_20270101.json。

尚缺真实独占 owner、ITS 命令和 LPI/redistributor 资源生命周期、PCI MSI 编程、PCIe/GCC/BHI 硬件启动、固件内存/FW_READY、WMI/HTT 数据面与真实 macOS 联网。Stage.output 仍为空；Wi-Fi 不能因这个映射宣称可用。平板未重启，无直接 MMIO 或新风扇实验。#40 两个验收包保持不变，电量/充电、扩展坞、自动温控、真休眠、蓝牙及全部日用目标继续 active。
