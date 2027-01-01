<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# 无线协议补全与独立复核

2027-01-01。按用户最新选择，OpenCode 的两个原会话使用同款 DeepSeek V4.1 Flash 1214 High 继续；已核对实际 assistant 模型元数据。历史 Free/Max 消息保留，不能声称所有历史消息都使用 High。代码经主代理审查、独立合成测试后合入本地开发分支；本记录写入时尚无新 GitHub 或实机结果。

蓝牙新增 patch+NVM 联合下载、一次受 owner 停止/恢复约束的波特率切换、真实最终版本/地址校验，以及有界按会话接收缓冲。复核修正了重复关键 tag、未验证 NVM 尾部、地址不匹配误成功、连续 H4 回复跨 FIFO 字边界丢字节，以及把有效数据读取误计为超时的问题。仅支持清醒模式、携带预期地址的 NVM；type-4 只支持恰好一组 type-2，多组配置拒绝。原始镜像不可变。仍无真实 owner/时钟/HCI 接入，不代表蓝牙可用。协议来源与限制见 BT_QCA_20270101.md。

Wi-Fi WLFW 新增 HOST_CAP 正确顺序、REQUEST_MEM/RESPOND_MEM、FW_MEM_READY/FW_READY、显式主机 DMA 授予与有界早到指示队列。否定回复、超时和部分失败保留内存；只有确认设备 DMA 静止后才能 retire，并清除全部就绪/在途状态。QMI、runtime、Transport 和 Stage 均防止重置覆盖仍持有的授予。Stage 没有真实内存 owner，仍 fail closed，output 为空。真实 ITS/MSI/PCIe/GCC/BHI、WMI/HTT 和 macOS Wi-Fi 接入仍缺。协议来源与限制见 WIRELESS_WLFW_ASYNC_20270101.md。

独立复核在冻结的合并源码快照进行，前后摘要一致。GCC/G++ ASan/UBSan 的协议、传输、页表、30,000 组合成报文检查和 31 组生产 Stage 生命周期测试全部通过。另有仓库外独立流式接收扫查：256 种载荷长度乘 4 种 FIFO 分片大小，共 1,024 组通过。合入时保留原 21 个 Stage 用例、7 个蓝牙交接用例和 3 个 Wi-Fi 内存寿命用例；测试编号互不重叠。CI 继续运行实际生产代码测试，并新增报文检查和独立优化栈帧检查。

九个无线生产 C 单元使用 -O2 -fstack-usage -Wframe-larger-than=2048 -Wall -Wextra -Werror 通过，最大静态单函数栈用量 640 字节。这是主机编译器的逐函数证据，不是全部平台回调或完整内核调用栈上界。精确编译/运行命令、输出、栈记录与源码摘要见配套 JSON；$SNAPSHOT 表示当次冻结目录。

未访问设备、没有重启、风扇动作、MMIO 或分区写入。平板保留 #40 macOS 触控单独失灵现场，键鼠可用；#47 候选尚未实机重测。无线协议主机测试不改变这些硬件结论，全部日用目标继续 active。
