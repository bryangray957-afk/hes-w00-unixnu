<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# WCN7850 MHI/IPCR 传输接入

日期：2027-01-01（Asia/Taipei）。本次只修改源码和运行主机测试，没有重启平板、切换原厂无线、执行 MMIO 或新风扇实验。无线仍未修好，#40 的两个既有验收包及其哈希没有变化。

## 已修正

- MHI 命令/状态事件使用 ER0（32项），IPCR 数据完成使用 ER1（256项），不再混入单一事件环。TX20/RX21 各64项，命令环128项。
- 只有观察到 AMSS EE 才允许发 START_CH。命令完成按命令 TRE 地址匹配，事件里的 CHID 不用于决定命令目标。
- 完成记录返回 RX 实际字节数，拒绝超长、零长、错误指针、错误事件环、失败和溢出完成。每方向最多一个未完成数据报，防止同一缓冲区被重复发布。
- 事件空槽和回收门铃独立于设备生产指针，支持环回绕。
- 新的 HesWcn7850Transport 将镜像、向量、128个通道上下文、两个事件上下文、命令上下文、五个环、TX/RX/控制消息缓冲区放入同一个固定 arena。所有 IOVA 都由布局产生，避免先前额外缓冲区物理地址被丢弃、环未初始化的缺口。
- Stage 在 owner 发布 BHI/MHI 前初始化这些上下文，READY/M0 后观察 EE、启动通道、发布 RX、发送 QRTR HELLO、筛选 WLFW NEW_SERVER。每次 QMI 交换等待 TX 完成，再返回事务号、消息号和对端匹配的回复。
- 被消费的 confirm_rx 数据包会发送 RESUME_TX；重复 HELLO 最多回应一次。无关 QMI 流量不会推进事务；服务删除、I/O失败、超时或时钟倒退会终止传输。
- 发现的消息保留在 RX 缓冲区供上层消费；下一次交换才重新发布 RX。控制消息有独立 DMA 缓冲区，避免覆盖正在发送的 QMI 请求。
- 未确认关闭 DMA 时保留 arena 并隔离 Stage，禁止重用、释放或替换 owner。
- 尚无 WMI/HTT，因此 Stage 的 output 回调为空，控制握手完成后不注册不能收发的 en0。

## 实际测试

tests/test_hes_wcn7850_transport.c 直接调用生产 Fw/Transport/QMI 代码。设备模型读取实际上下文、门铃和 TRE，再写入独立构造的事件及 QRTR/QMI 回复。模型不修改主机运行时索引以伪造完成。

- GCC：C11、Wall/Wextra/Werror、ASan+UBSan，通过。
- Clang：C11、O2、Wall/Wextra/Werror，通过。当地 Clang 缺少 sanitizer 运行库，因此没有将其记录成 Clang ASan 通过。
- 146条 QMI 请求完成含141段 BDF 的现有 WLFW 状态机，292次 RESUME_TX；TX/RX和数据事件环多次回绕。这里所有数据是合成测试内容，不是固件或实机网络包。
- 39组启动、事件、传输、门铃和时钟故障，以及陈旧事务后正确回复、负面 QMI 回复。错误后的再次调用不再发门铃。
- 额外覆盖 DMA 布局边界和修改拒绝、初始化失败不改输出/内存、100次控制通知和600次数据完成，逐项检查错误事件不改变运行时。
- 既有无线协议/SMMU/UART/蓝牙测试仍通过。
- checks.yml 已加入新测试；build-hes-wireless.py 已加入新对象。完整 macOS 内核 #41 及检查 #71/#72 全部成功，日志已审阅，见 BUILD_41_CI_20270101.md；仍无实机绿灯。

- 额外9组直接执行生产 Stage.cpp 的主机测试通过，覆盖申请、清理和 StageBoot 失败，见 BUILD_41_CI_20270101.md。

## 仍缺什么

1. 真实调用 hes_wcn_stage_bind 的平台 owner 仍不存在。它必须证明两条流、上下文 bank/ASID、页表、时钟和 MSI 的独占归属，提供 BHI/BHIe 启动、事件快照及真正完整的关闭。看到空闲 bank 不能作为独占证明。
2. owner 的门铃回调必须清理 DMA 和上下文 WP，并用正确屏障发布；producer 必须同步所选事件上下文、事件内容和完成的 RX。主机模型无法验证 ARM 缓存或实际 PCIe/SMMU。回调本身也必须有界。
3. 后续已补上 QRTR 紧凑 v2（版本字节3）和旧目标控制端口解析，独立样本及混合格式主机握手通过，见 QRTR_COMPAT_20270101.md。发送仍为v1，尚未实机确认固件格式；未实现的 MHI 完成类型仍会拒绝。
4. QMI 使用现有的精简 WLFW 配置/分段 BDF 序列。测试中的成功应答不能证明 kiwi_v2 接受该序列。固件内存请求、FW_READY 等指示的实际处理，以及 CE/WMI/HTT 初始化仍待实现。当前会消费无关指示并处理流控，但不会伪造它们要求的资源。
5. 尚未实现关联、密钥安装、HTT 收发和 macOS 无线控制；因此不能报告 Wi-Fi 开关或联网可用。蓝牙、睡眠、风扇和日用外设验收没有从本次无线测试获得实机通过证据。

## 协议核对来源

固定核对 Linux v6.18 官方仓库的硬件/线上记录定义和 WCN7850 配置。参考副本仅放在工作区忽略目录 build/fan-next/wcn-reference/linux-v6.18，没有复制 Linux 的实现进入 BSD 源文件。独立实现的协议事实包括通道/事件索引、44字节上下文、16字节TRE、事件字段及20字节QRTR控制负载。

| 上游路径 | SHA256 |
| --- | --- |
| drivers/bus/mhi/common.h | bed7992151ca7af159d162c5244fb182a992e64bcb098b8b645dd3d1c7303d8d |
| drivers/bus/mhi/host/internal.h | bf3c42fc97db1dee0067be9db736345c55b3992d320377ee976af2b32ea61c7c |
| drivers/bus/mhi/host/main.c | 6a373965a2ebf6ed70077eea57a771f7deb35813cf2c15aaf1c15165511c13c7 |
| drivers/bus/mhi/host/init.c | 93be06f4515916e6ee2ec6fe892d9e793f362b15f4cee0c0ef00effe64bbc213 |
| drivers/net/wireless/ath/ath12k/mhi.c | 7f7ef418c78e4d2f3e2ab88681d055a7000e58657a8462f2f54c7171ad11cb05 |
| net/qrtr/af_qrtr.c | 13c230074182a50690103bfceb71a84ede0dc21fad9c33bbbfea16a8a37a49e1 |
| net/qrtr/ns.c | c57b3cb3e3e2b29a2672de5a848453f4db8ad0bca9b402d73d8e374fb365ecd7 |
| include/uapi/linux/qrtr.h | b3f919d3f58984e4895dab7e753aaed2d4069c030b81b8e8bd743d603ade3957 |
