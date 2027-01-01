<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# WCN7850 WLFW 异步内存请求与就绪握手

日期：2027-01-01（Asia/Taipei）。本次仅修改主机协议源码、合成测试与分析记录；没有访问设备、USB/ADB/fastboot、MMIO、固件或无线硬件。Stage.output 仍为空，WMI/HTT、ITS/MSI 生命周期、owner 启动与真实固件下载/无线电仍未完成；下列测试只证明协议软件行为，不是硬件成功。

## 固定协议参考

使用 Linux v6.12 标签的公开源码文本作为协议依据，仅查阅 QMI/QRTR 线格式与 WLFW 调用顺序，未复制第三方实现或把参考源码放入仓库：

| 文件 | URL | SHA-256 |
| --- | --- | --- |
| ath12k qmi.c | https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/net/wireless/ath/ath12k/qmi.c | `69b3f6a738b858ccb508ee808a8a920268a078fd67570dd2b84f35f4e8dc5d17` |
| ath12k qmi.h | https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/net/wireless/ath/ath12k/qmi.h | `ce1765440726b5a0a62def129cd5ccf3501c13db41de89882b9e54383df8721d` |
| QMI 内核头 | https://raw.githubusercontent.com/torvalds/linux/v6.12/include/linux/soc/qcom/qmi.h | `688f94ee0c076edd5dad6a6d3d5f988fda10d8b12922df711252ad9844566854` |
| QMI 编解码 | https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/soc/qcom/qmi_encdec.c | `bb2d15fbe02506701b2f0ec1b3621ec7c13400260a1fcc527186f23ec5e1c9cf` |
| QRTR uapi 头 | https://raw.githubusercontent.com/torvalds/linux/v6.12/include/uapi/linux/qrtr.h | `b3f919d3f58984e4895dab7e753aaed2d4069c030b81b8e8bd743d603ade3957` |
| QRTR socket | https://raw.githubusercontent.com/torvalds/linux/v6.12/net/qrtr/af_qrtr.c | `13c230074182a50690103bfceb71a84ede0dc21fad9c33bbbfea16a8a37a49e1` |
| QRTR name service | https://raw.githubusercontent.com/torvalds/linux/v6.12/net/qrtr/ns.c | `c57b3cb3e3e2b29a2672de5a848453f4db8ad0bca9b402d73d8e374fb365ecd7` |

## 线顺序与条款

- 由 `ath12k_qmi_event_server_arrive()`：发送 IND_REGISTER(0x20)，再发送 HOST_CAP(0x34)。本实现据此固定启动顺序 `IND_REGISTER -> HOST_CAP -> 等 REQUEST_MEM`。Linux 在同一函数前部另有 best-effort PHY_CAP(0x57) 探测 MLO 能力，其结果不是本单芯片启动依赖，本实现不发送且不消费 MLO 能力。
- IND_REGISTER 请求按 Linux `ath12k_qmi_fw_ind_register_send()` 的启用项编码：TLV `0x10` fw_ready=1、`0x15` client_id=`0x4b4e454c`、`0x16` request_mem=1、`0x17` fw_mem_ready=1、`0x18` fw_init_done=1、`0x1b` cal_done=1；响应允许 result TLV `0x02` 与可选 `0x10` fw_status(len=8)。
- HOST_CAP(0x34) 按 `ath12k_qmi_host_cap_send()` 的最小字段编码：`0x10` num_clients=1(u32)、`0x14` bdf_support=1、`0x16` m3_support=1、`0x17` m3_cache_support=1、`0x1a` cal_done=0、`0x1c` mem_cfg_mode=0（`ATH12K_QMI_TARGET_MEM_MODE_DEFAULT`）。该响应仅含 result TLV；硬件 feature_list 未提供，不伪造。
- 收到 REQUEST_MEM(0x35) 后，主机按 `ath12k_qmi_request_mem_ind_msg_v01` 的嵌套格式验证每个段：TLV `0x01` 为 count + 原始嵌套段（无内层 TLV 头），每段 `size u32/type i32/mem_cfg_len u8`，最多 2 个配置，每个 `offset u64/size u32/secure u8`；拒绝 0 段、超过 52 段、截断/尾随、重复 TLV、非法 secure、溢出或配置越界。通过后由显式 owner 逐段授予主机已映射 DMA，并发送 RESPOND_MEM(0x36)（TLV `0x01` count + 每段 `addr u64/size u32/type i32/restore u8`）。只有收到正 RESPOND_MEM 响应后才标记内存已确认。
- FW_MEM_READY(0x37) 只接受已请求且已确认内存后到达的零事务指示；它把状态推进到目标 CAP(0x24)，随后发送 BDF(0x25) 分段，最后发送 M3_INFO(0x3c)，对应 `ath12k_qmi_event_load_bdf()` 的 `request_target_cap -> load_bdf -> m3_info`。FW_READY(0x38) 只接受 BDF 完成且 M3 请求完成后的零事务指示；之后按 `ath12k_qmi_firmware_start()` 发送 WLAN_INI(0x2f)、WLAN_CFG(0x23)、WLAN_MODE(0x22 mission mode 0)。普通 RPC 成功回复不会代替 FW_MEM_READY 或 FW_READY。
- QMI 响应的 txn/id/peer/本机地址和 result/error 关系保持严格校验；任一负结果使状态为 FAILED，不推进后续阶段，不释放已授予内存。未知、错误 peer/端口、重复、乱序、非零 txn 的指示被拒绝且不推进状态；只接受 REQUEST_MEM/FW_MEM_READY/FW_READY 三种已注册指示。

## 交错指示与有界缓存

- `HesWcn7850Transport` 在同步请求等待匹配回复期间，会把同 peer/本机地址的合法零事务支持指示（REQUEST_MEM/FW_MEM_READY/FW_READY）原样复制到有界缓存 `HES_WCN_IND_QUEUE=4`、每项最多 `HES_WCN_IND_MAX=2112` 字节；超过上限立即置 transport failed。它不会在回复前把指示交给 QMI 状态机。
- `hes_wcn_transport_receive()` 先返回已缓存指示，否则等待新的合法指示。`HesWcn7850Fw` 只有在 QMI 处于对应等待阶段时才调用 `hes_wcn_qmi_indication()`。因此 REQUEST_MEM 可早于 IND_REGISTER/HOST_CAP 回复到达，FW_MEM_READY 可早于 RESPOND_MEM 回复到达，FW_READY 可早于 M3 回复到达，但都只会在相关的正回复之后应用；负回复后缓存指示不会生效。
- 重复/过量指示不会重复推进状态；缓存溢出或等待超时使本次握手失败。超时或否定回复后已授予主机内存仍保持有效，不调用 release。

## 主机内存所有权与关闭责任

- `struct hes_wcn_qmi_mem_owner` 是调用者提供的内存所有者：`grant(ctx, req, out)` 只能在解析并验证 REQUEST_MEM 后，由主机代码分配/提交已经映射的 DMA 区域；固件提供的地址从不被当作可映射权限。仅支持主机可用的区域类型 `1 HOST_DDR`、`3 M3_DUMP`、`4 CALDB`、`9 PAGEABLE`；`0 MSA`、`2 BDF`、`5 DPD` 及其他类型 fail closed 且不调用 grant。
- 授予结果必须类型精确匹配、DMA 地址 4 KiB 对齐、位于 WCN IOVA aperture 内、非零且覆盖请求段大小，不能与 M3 镜像或已有授予重叠；否则本地失败，已成功返回的授予仍记入 QMI 状态以便后续释放。
- 授予持久保存在运行时 `struct hes_wcn_qmi` 中，不放在每次调用栈上。`hes_wcn_qmi_retire_memory(q, false)` 不释放任何东西也不修改状态；只有调用者在设备 DMA 确认静止（例如 owner shutdown 成功）后传入 `true` 才会逐项调用可选 `release(ctx, grant)`，并清除整个握手/就绪/RPC 状态（`phase=UNINIT`、`txn=0`、`waiting=false`、`fw_ready/fw_mem_ready=false`），之后只有重新 `hes_wcn_qmi_init()` 才能再次成功使用。错误、负回复、超时或部分失败都不自动释放或重分配。
- 生命周期契约：`struct hes_wcn_qmi` 首次使用前必须零初始化（静态存储、`= {0}` 或 memset）。`hes_wcn_qmi_fresh()` 只对零/UNINIT 且无配置、peer、pending RPC、readiness 或 retained grant 的对象返回 true；`hes_wcn_qmi_init()` 拒绝任何 live 状态且不修改对象，避免读取/覆盖未初始化的 C 对象，也不会用 memset 丢掉 live grant。`hes_wcn_fw_init()`、`hes_wcn_transport_init()` 和 Stage `resetWifiStageLocked()` 同样在 memset/释放前检查 QMI fresh：存在保留授予或 in-flight QMI 时拒绝重置，Stage 会将自身隔离并保留 arena/表；`stageFinish()` 只在 owner shutdown 确认 DMA quiesce 后才调用 retire。调用者必须先显式完成 quiesced retire，才可重新初始化运行时。
- `HesWcn7850Stage` 没有可用的 firmware 内存区域所有者，因此其 `client.mem_owner` 保持 NULL，REQUEST_MEM 会 fail closed；Stage.output 仍为 NULL。真实 owner 必须提供并映射这些区域，且在调用 retire 前完成 DMA quiesce/设备关闭。未确认关闭时 Stage 仍隔离 arena、所有 DMA 引用和任何 retained QMI grant。

## 测试与栈证据

- 主协议测试 `tests/test_hes_wcn7850_proto.c`：验证 HOST_CAP 字段、Linux 顺序、REQUEST_MEM 嵌套解析/52 段边界/截断/溢出/重复 TLV、三种指示、错误 peer/txn/顺序/重复、offset/size/secure 策略、owner 拒绝/部分失败/对齐/重叠/越界、负结果保留授予与 quiesce 后释放；新增生命周期测试覆盖 live grant 禁止 reinit、retire(false) 无修改、retire(true) 失效 DONE/部分错误/pending RPC、显式 quiesce 后释放一次以及 fresh init 重建。
- 传输测试 `tests/test_hes_wcn7850_transport.c`：独立构筑 V1/compact/legacy QRTR/QMI 线包并验证请求字段；严格 peer 拒绝旧顺序；覆盖 REQUEST_MEM 早于 IND_REGISTER/HOST_CAP 回复、FW_MEM_READY 早于 RESPOND_MEM 回复、FW_READY 早于 M3 回复、错误 peer/重复/意外/缓存溢出、负回复带 pending 指示、部分授予/无 owner/超时保留、fw_init/transport_init 在 live grant 上拒绝重置且不改写对象、原有启动/I/O/时钟回归与 149 请求大 BDF 回绕。
- Stage 主机测试覆盖 DMA 寿命、隔离、Stage.output==nullptr，以及 live QMI reset 隔离、shutdown 确认后 retire 释放、失败 shutdown 保留 QMI grant 不释放三种新增路径。
- 外部合成探针 `../review_wifi_lifetime.c`（未修改）用 GCC ASan/UBSan 重编运行输出：`live_grant_reinit_accepted=0 retained_count=1 releases=0`、`retired=1 still_done=0 still_fw_ready=0 releases=1`。
- GCC `-O2 -fstack-usage -Wframe-larger-than=2048` 编译改动的生产 C 文件通过。最大栈帧为 `hes_wcn_qmi_decode` 528 B、`hes_wcn_qmi_request` 352 B、`hes_wcn_qmi_indication` 320 B、`hes_wcn_qmi_response` 144 B、`hes_wcn_qmi_fresh` 8 B、`hes_wcn_qmi_init` 48 B、`hes_wcn_qmi_retire_memory` 48 B、`hes_wcn_fw_wlfw` 80 B、`hes_wcn_fw_init` 160 B、`hes_wcn_transport_init` 336 B、`hes_wcn_transport_exchange` 80 B、`hes_wcn_transport_receive` 80 B、`receive` 240 B、`pump` 160 B、`hes_wcn_dma_plan` 368 B。最坏嵌套路径约 `Fw.wlfw(80) -> receive(240) -> qmi_decode(528) -> tlv_decode(8)`，远低于 2 KiB；无任何消息或调用帧嵌入 52 段数组，large persistent grant table 只在 `struct hes_wcn_qmi` 中。
