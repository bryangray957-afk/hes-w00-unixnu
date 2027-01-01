<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# 无线共享 DMA 的内存属性与发布顺序

日期：2027-01-01（Asia/Taipei）。本变更修复真实 owner 接入前的内存契约，不表示硬件 DMA 已验证或 Wi-Fi 已联网。

MHI 上下文长 44 字节；CPU 更新的 WP 和设备更新的 RP 可共用缓存行。默认 WB 映射下，按上下文 clean/invalidate 整行可能覆盖另一方的新值。Stage 改用 IOBufferMemoryDescriptor 的 kIOMapWriteCombineCache。固定 XNU 版本将此选项传给实际映射，ARM 的 WCOMB 在普通内存上为 Normal NC；项目 0010 补丁为相应 DRAM 映射指定 Outer Shareable。不能用映射为 Device 的 InhibitCache 替代，因为上下文含未对齐字段。

CPU 与设备须使用相容属性：arena 的 SMMU MAIR0 Attr0 为 0x44（Normal NC）。Stage 现在创建实际的 4K 页表树，叶项为 AttrIndx=0、SH=2（Outer Shareable），禁止 WB 别名和对共享上下文做缓存行清理。Stage 独立分配、准备并保留不可变的 NC 页表池；SMMU 表遍历也改为 NC/Outer Shareable，不再沿用 #43 的 WB 表遍历契约。页表地址与 owner 返回值必须一致，关闭失败同时保留 arena 和页表。详见 WIRELESS_TABLES_20270101.md。

Stage 在 reserve、launch 和每次 doorbell 回调前执行 ARM64 dsb sy，先完成页表、上下文、描述符和载荷的 NC 写入；在成功的 producer 快照后再次执行，约束后续事件与载荷读取。owner 必须通过同一 NC 映射实际读取所选事件 RP，并提供有界、有序的 MMIO，不能返回缓存快照。主机替身使用顺序一致原子屏障，仅用于编译与生命周期回归，不能证明 ARM DMA 顺序。

依据为 Apple XNU 固定提交 ac9718fb1af618d5ce8678d0dc6e8a58f252216f 的 iokit/Kernel/IOBufferMemoryDescriptor.cpp、iokit/Kernel/IOMemoryDescriptor.cpp、osfmk/arm/pmap/pmap.c、osfmk/arm64/proc_reg.h，以及本仓库 patches/xnu-12377/0010-hes-scanout-writecombine.patch。原始文件仅在本机忽略目录保存；各文件 URL、大小和 SHA256 保存在该目录 SOURCES.json，不把参考源码或固件加入本提交。

页表与生命周期新增回归见 WIRELESS_TABLES_20270101.md。此前 #43 的九组 Stage、39 组 Transport 故障及三组 146 请求合成握手记录保留在 BUILD_43_CI_20270101.md；不得把这些测试当作硬件属性别名、总线排序或真实关停证明。

无真实 owner 绑定，stage.output 继续为空。没有执行新的设备写入、重启或风扇实验；#40 两个验收包保持原样，尚未实测。
