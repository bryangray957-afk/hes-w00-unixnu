<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# 无线 LPI 的 CPU 分发路径

日期：2027-01-01（Asia/Taipei）。原 ArmCpu::interrupt 把所有 INTID>=1020 视为停止条件，因此未来 ITS 投递的 LPI 无法分发或 EOI。此次只补齐 CPU 软件路径，没有启用 ITS、LPI 或无线设备。

ArmCpuIrq.cpp 将 0..31、32..1019、1020..1023、EPPI/ESPI、8192..0xffffff 分开处理。特殊编号不写 EOIR；保留编号及尚未支持的扩展中断停止并报告，绝不按普通 SPI 地址写寄存器。LPI 走独立固定 64 项表，编号查找有界，不用 24 位编号索引数组。未注册 LPI 只记录并 EOI，不写 GICD_ICENABLER。

armcpu_lpi_attach 只注册软件回调，不分配 INTID，不验证资源所有权，也不操作 ITS/redistributor。调用方须先取得真实硬件资源，在启用消息前注册。调用方在普通线程串行注册；IRQ 读侧无锁、无分配。release/acquire 发布完整路由，计数用原子操作；路由、代码和 context 保留到平台关闭，没有卸载、替换或槽位重用。注册失败不能当作设备启用许可。

由于 ITS/redistributor 的电源生命周期尚缺，开启平台睡眠的启动配置拒绝 LPI 注册。睡眠等待另外防止已注册 LPI 进入深睡；意外观察到较大编号时退出等待，留给恢复后的正常分发。HPPIR/IAR 竞争中实际确认的未知 LPI 会记录并 EOI 后退出等待，避免数组越界或挂住优先级。没有因此宣称实现真休眠。

构建脚本实际把 ArmCpuIrq.o 与 ArmCpu.o 一同放入 BaldurArmCpu 归档，并安装到 XNU 使用的 ArmCpu 归档路径。仅新增独立源码而遗漏归档的情况不会算完成。

主机检查执行生产 ArmCpu::interrupt、sleepAcknowledge、注册包装函数及独立路由模块；测试只替换架构寄存器指令和外围内核接口。八组场景涵盖 timer/IPI/SPI/LPI 混合、四个特殊编号、扩展及保留编号、意外私有中断、睡眠确认、130 次 LPI 连续分发和注册错误/容量上限。检查回调先于 EOI、特殊编号无 EOI、未知 LPI 不写 SPI 寄存器。另一测试逐一检查全部 16777216 个 24 位编号，并验证四个并发读者观察后续发布的 64 个路由。

GCC/G++ ASan/UBSan、Clang O2 通过；15 组无线 Stage 生命周期回归通过。ThreadSanitizer 在本机 WSL 因 unexpected memory mapping 无法可靠启动，未得到其通过证据，也不据此宣称已证实无竞争。详细日志和 Arm 官方 Trusted Firmware v2.12.0 编号定义的来源摘要见 WIRELESS_LPI_LOCAL_20270101.json。

真实 owner 绑定、ITS 命令/资源管理、redistributor 属性/待决表、MSI 稀疏映射、PCIe/GCC/BHI 启动、固件内存/FW_READY、WMI/HTT、macOS 联网及蓝牙 HCI 仍未完成。Stage.output 继续为空。本轮没有制作新 EFI、重启平板、直接 MMIO 或风扇实验；#40 日用包仍待在场验收。
