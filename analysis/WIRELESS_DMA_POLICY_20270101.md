<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# 无线共享 DMA 的内存属性与发布顺序

日期：2027-01-01（Asia/Taipei）。本变更修复真实 owner 接入前的内存契约，不表示硬件 DMA 已验证或 Wi-Fi 已联网。

MHI 上下文长 44 字节；CPU 更新的 WP 和设备更新的 RP 可共用缓存行。默认 WB 映射下，按上下文 clean/invalidate 整行可能覆盖另一方的新值。Stage 改用 IOBufferMemoryDescriptor 的 kIOMapWriteCombineCache。固定 XNU 版本将此选项传给实际映射，ARM 的 WCOMB 在普通内存上为 Normal NC；项目 0010 补丁为相应 DRAM 映射指定 Outer Shareable。不能用映射为 Device 的 InhibitCache 替代，因为上下文含未对齐字段。

CPU 与设备须使用相容属性：arena 的 SMMU MAIR0 Attr0 改为 0x44（Normal NC）；未来 owner 必须把所有 arena 页映射为 AttrIndx=0、SH=2（Outer Shareable），禁止 WB 别名和对共享上下文做缓存行清理。本函数并不创建或检查叶页表，实际 owner 及页表构造仍缺失。SMMU 的 WB 页表遍历属性描述独立页表池，不是 arena 数据；该池仍需独立 pin、clean 和所有权管理。

Stage 在 launch 和每次 doorbell 回调前执行 ARM64 dsb sy，先完成上下文、描述符和载荷的 NC 写入；在成功的 producer 快照后再次执行，约束后续事件与载荷读取。owner 必须通过同一 NC 映射实际读取所选事件 RP，并提供有界、有序的 MMIO，不能返回缓存快照。主机替身使用顺序一致原子屏障，仅用于编译与生命周期回归，不能证明 ARM DMA 顺序。

依据为 Apple XNU 固定提交 ac9718fb1af618d5ce8678d0dc6e8a58f252216f 的 iokit/Kernel/IOBufferMemoryDescriptor.cpp、iokit/Kernel/IOMemoryDescriptor.cpp、osfmk/arm/pmap/pmap.c、osfmk/arm64/proc_reg.h，以及本仓库 patches/xnu-12377/0010-hes-scanout-writecombine.patch。原始文件仅在本机忽略目录保存；各文件 URL、大小和 SHA256 保存在该目录 SOURCES.json，不把参考源码或固件加入本提交。

本机 GCC/G++ ASan/UBSan：九组生产 Stage 生命周期/启动失败、无线协议和 Transport 故障测试通过。Clang O2：无线协议及 Transport 测试通过。测试断言分配包含 WriteCombine、SMMU MAIR0 为 0x44；包括原 39 组故障与三组 146 请求合成握手。硬件属性别名、总线排序和真实关停仍待 owner 接入后的实机验证。

无真实 owner 绑定，stage.output 继续为空。没有执行新的设备写入、重启或风扇实验；#40 两个验收包保持原样，尚未实测。
