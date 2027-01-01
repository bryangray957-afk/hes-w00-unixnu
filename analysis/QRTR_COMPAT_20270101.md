<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# QRTR 接收格式兼容修复

日期：2027-01-01（Asia/Taipei）。这是无线控制传输的源码修复，尚未证明平板的固件实际使用哪种格式，也不代表 Wi-Fi 已联网。

此前解码器只接受32字节的 v1 头。现在发送仍使用 v1，接收可解析 v1 和16字节的紧凑 v2 头（线上版本字节为3）。紧凑格式的可选头长度先进行边界检查，再跳过其内容；仅使用 confirm_rx 标志，忽略其余标志位。紧凑控制端口0xfffe扩展为0xfffffffe，旧目标控制端口0xffff也归一化。节点编号保持线上原值，不臆测16位广播值；v1源端口及紧凑源端口0xffff均不改写。

所有报文必须包含完整的头、有效负载及四字节填充，整体长度必须对齐；拒绝截断、额外尾部、版本字节2、无效类型、零长度、超长和不足20字节的NEW_SERVER/RESUME_TX。失败时不修改输出视图。QMI事务与服务身份筛选继续执行，未改变待处理事务、流控或DMA的所有权规则。

验证：

- GCC C11、Wall/Wextra/Werror、ASan/UBSan：无线协议和Transport测试均通过。
- Clang C11、O2、Wall/Wextra/Werror：相同两组测试均通过；未声称Clang sanitizer通过。
- 独立构造的紧凑线上样本，覆盖未对齐输入、非零填充、未知标志、全部256种可选头长度、截断及失败不修改输出。
- 三组完整主机握手分别使用紧凑、旧目标控制端口及混合接收格式；每组146条合成QMI请求、141段合成BDF、292次RESUME_TX，跨多次环回绕，发送仍为v1。原v1路径和39组故障测试继续通过。

此前只在忽略目录保存的九组生产Stage生命周期测试已迁入tests/test_hes_wcn7850_stage.py，并加入checks.yml。本机使用GCC/G++及ASan/UBSan运行九组全部通过，覆盖申请拒绝、准备失败、无效grant、关闭失败保留DMA及launch/READY/producer失败。测试在临时目录创建IOKit替身并直接编译当前生产Stage.cpp；不读固件、不连接设备，也不验证真实IOKit和硬件关闭。

格式依据为固定Linux v6.18官方仓库的net/qrtr/af_qrtr.c，SHA256为13c230074182a50690103bfceb71a84ede0dc21fad9c33bbbfea16a8a37a49e1。只使用其线上记录的字段事实，未复制上游实现。参考副本位于工作区忽略目录，未提交。

真实平台owner、PCIe/GCC/BHI启动、DMA缓存一致性、固件内存请求和FW_READY处理、CE/WMI/HTT及macOS关联联网仍未完成。本次不修改或启动#40两套实机验收包，也不进行风扇试转或设备写入。
