<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# WCN7850 固定页表与生命周期

日期：2027-01-01（Asia/Taipei）。这是无线真实 owner 的必要内存部分，尚无实际 owner 绑定、硬件启用或联网证据。

新增 HesWcn7850Tables.c 创建 36 位输入、40 位输出、4K 粒度的三级 Stage-1 页表。当前仅映射 Stage 的连续 arena，大小不超过32 MiB，位于去除保留 MSI 页后的既有数据窗口，末端不跨入 IPA。窗口在单个1 GiB L1槽内；最坏情况需一个L1、一个L2和17个L3，共19页（76 KiB）。所有未使用项均为无效，不创建块映射、身份映射、页表自映射或窗口外别名。

叶项采用 Normal NC 的 AttrIndx=0、Outer Shareable、AF、nG、允许非特权 DMA 读写及 UXN/PXN。使用默认非安全 AArch64 S1 格式，没有启用平台 NS quirk。架构位定义参考 Linux v6.18 的 drivers/iommu/io-pgtable-arm.c，来源、长度及摘要另存 WIRELESS_TABLE_SOURCES_20270101.json；没有复制其映射算法或 GPL 实现。

Stage 通过第二个 IOBufferMemoryDescriptor 分配并准备独立连续页表池，采用与 arena 相同的 Outer Shareable Normal NC CPU 映射。SMMU TCR 的 IRGN0/ORGN0 设为 NC，SH0 为 Outer Shareable。表池不与 DMA arena 的物理范围重叠，也不包含在设备可访问的叶映射中。此选择避免借用 Apple 平台默认 coherent-I/O 缓存操作来假定 Qualcomm 已经一致。

页表在交给 owner 前完整生成并执行 dsb sy，整个拥有期内不可修改。reserve 接收实际 map；Stage 再次核对两个描述符的连续物理范围，并拒绝 owner 返回的不同 TTBR0。成功关闭后才允许同时释放 arena 和页表；关闭失败会保留两者并拒绝重用。新增第二次分配/prepare/连续段失败、物理重叠、错误根地址正常退出和错误根地址关闭失败测试。

独立测试从三级描述符重新构造虚拟地址，检查每个有效叶的物理地址、权限和属性，枚举所有未用项并统计唯一页表引用，覆盖74组完整树、8192种 arena 长度、2 MiB边界、40位末端、两种相邻物理布局、非法跨度和拒绝后不改输出。生产 Stage 生命周期测试扩展至15组。主机测试不能证明硬件实际使用了这些页表。

仍未实现 MSI/ITS 的独占分配及其额外稀疏映射，不能拿原厂 MSI 保留窗口代替资源授予；当前表不映射 MSI，因此不能据此启用真实设备。流、bank、ASID 的权属仍由真实 owner 建立，不能从“看似空闲”的寄存器推导。PCIe/GCC/BHI 启动、完整关闭和数据面继续保留，stage.output 仍为空。未重启、刷写或执行新的风扇实验。
